#include "controller.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>
#include <WiFi.h>

#include "board_pins.h"
#include "config.h"
#include "log.h"
#include "validation.h"

namespace {

// Simple whitespace tokenizer that respects double quotes.
// Returns the number of tokens found.  Tokens are NUL-terminated strings
// pointing into `line` (which is modified in place).
size_t tokenize(char* line, char* tokens[], size_t maxTokens) {
  size_t count = 0;
  char* p = line;
  while (*p != '\0' && count < maxTokens) {
    // Skip leading whitespace.
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
      *p++ = '\0';
    }
    if (*p == '\0') {
      break;
    }
    if (*p == '"') {
      // Quoted token.
      ++p;  // skip opening quote
      tokens[count++] = p;
      while (*p != '\0' && *p != '"') {
        ++p;
      }
      if (*p == '"') {
        *p++ = '\0';
      }
    } else {
      tokens[count++] = p;
      while (*p != '\0' && *p != ' ' && *p != '\t' &&
             *p != '\r' && *p != '\n') {
        ++p;
      }
      if (*p != '\0') {
        *p++ = '\0';
      }
    }
  }
  return count;
}

}  // namespace

// ===========================================================================
// Controller
// ===========================================================================

const char* Controller::stateName(Controller::State s) {
  switch (s) {
    case Controller::State::Idle: return "idle";
    case Controller::State::Listening: return "listening";
    case Controller::State::Thinking: return "thinking";
    case Controller::State::Speaking: return "speaking";
    case Controller::State::Laugh: return "laugh";
    case Controller::State::Confused: return "confused";
    case Controller::State::Retry: return "retry";
    case Controller::State::Quota: return "quota";
    case Controller::State::Sleeping: return "sleeping";
    case Controller::State::Auth: return "auth";
  }
  return "unknown";
}

Controller::Controller(DisplayDriver& display, FaceController& face,
                       audio::AudioEngine& audio, NetClient& net,
                       TouchAxs5106l& touch)
    : display_(display),
      face_(face),
      audio_(audio),
      net_(net),
      touch_(touch) {}

Controller::~Controller() {
  if (recordWavBuf_ != nullptr) {
    heap_caps_free(recordWavBuf_);
    recordWavBuf_ = nullptr;
  }
  if (playbackBuf_ != nullptr) {
    heap_caps_free(playbackBuf_);
    playbackBuf_ = nullptr;
  }
}

bool Controller::begin() {
  if (begun_) {
    return true;
  }

  // Load settings from NVS.
  settings::load();

  // Allocate audio buffers in PSRAM.
  recordWavBuf_ = static_cast<uint8_t*>(heap_caps_malloc(
      cfg::kRecordBufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  playbackBuf_ = static_cast<uint8_t*>(heap_caps_malloc(
      cfg::kPlaybackBufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (recordWavBuf_ == nullptr || playbackBuf_ == nullptr) {
    logLine("controller: PSRAM audio buffer allocation failed");
    return false;
  }

  // Initialise network/TLS (requires Wi-Fi to be connected by the caller).
  if (!net_.begin()) {
    logLine("controller: network/TLS initialisation failed");
    // Non-fatal: we can still operate in a degraded mode.
  }

  // Start in Idle.
  enterState(State::Idle);
  begun_ = true;
  logLine("controller: initialised");
  return true;
}

void Controller::loop() {
  uint32_t now = millis();

  // Touch polling.
  TouchEvent ev;
  if (touch_.poll(now, ev)) {
    lastTouchMs_ = now;
    onTap(ev);
  }

  // Audio events.
  audio::Event aev;
  if (audio_.pollEvent(aev, 0)) {
    switch (aev) {
      case audio::Event::RecordDone:
        onRecordDone();
        break;
      case audio::Event::PlayDone:
        onPlayDone();
        break;
      case audio::Event::Error:
        logLine("audio: error event");
        if (state_ == State::Listening || state_ == State::Speaking) {
          enterState(State::Confused);
        }
        break;
      default:
        break;
    }
  }

  // State machine updates (handles Speaking download/play, Retry wait, etc.).
  updateState(now);

  // Battery polling.
  if (now - lastBatteryMs_ >= cfg::kBatteryPollMs) {
    updateBattery();
    lastBatteryMs_ = now;
  }

  // Backlight idle dimming.
  updateBacklight();

  // Serial console.
  processSerial();

  // Periodic status log (only when enabled).
  if (cfg::kStatusLogEveryNSeconds > 0) {
    static uint32_t lastStatusLog = 0;
    if (now - lastStatusLog >= cfg::kStatusLogEveryNSeconds * 1000u) {
      lastStatusLog = now;
      logStatus();
    }
  }
}

void Controller::enterState(State newState) {
  if (state_ == newState) {
    return;
  }
  state_ = newState;
  stateEnteredMs_ = millis();
  nextStateAfterMs_ = 0;
  logLine("controller: state -> %s", stateName(state_));

  switch (state_) {
    case State::Idle:
      face_.requestMode(FaceMode::Idle);
      autoRetryCount_ = 0;
      retryWaitUntilMs_ = 0;
      pendingAudioUrl_[0] = '\0';
      break;
    case State::Listening:
      face_.requestMode(FaceMode::Listening);
      startRecording();
      break;
    case State::Thinking:
      face_.requestMode(FaceMode::Thinking);
      startThinking();
      break;
    case State::Speaking:
      face_.requestMode(FaceMode::Speaking);
      break;  // downloadAndPlay() is called from updateState()
    case State::Laugh:
      face_.requestMode(FaceMode::Laugh);
      nextStateAfterMs_ = stateEnteredMs_ + cfg::kLaughFaceHoldMs;
      break;
    case State::Confused:
      face_.requestMode(FaceMode::Confused);
      nextStateAfterMs_ = stateEnteredMs_ + cfg::kConfusedFaceHoldMs;
      break;
    case State::Retry:
      face_.requestMode(FaceMode::Retry);
      break;
    case State::Quota:
      face_.requestMode(FaceMode::Quota);
      break;
    case State::Sleeping:
      face_.requestMode(FaceMode::Sleeping);
      break;
    case State::Auth:
      face_.requestMode(FaceMode::Auth);
      break;
  }
}

void Controller::updateState(uint32_t now) {
  // Auto-transitions for timed states.
  if (nextStateAfterMs_ != 0 && now >= nextStateAfterMs_) {
    nextStateAfterMs_ = 0;
    if (state_ == State::Laugh || state_ == State::Confused) {
      enterState(State::Idle);
    }
    return;
  }

  // Speaking state: download reply audio, then play it.
  if (state_ == State::Speaking && playbackBufBytes_ == 0 &&
      pendingAudioUrl_[0] != '\0') {
    downloadAndPlay();
    return;
  }

  switch (state_) {
    case State::Retry:
      if (retryWaitUntilMs_ != 0 && now >= retryWaitUntilMs_) {
        if (autoRetryCount_ < cfg::kMaxAutoRetries) {
          enterState(State::Listening);
        } else {
          enterState(State::Idle);
        }
      }
      break;
    default:
      break;
  }
}

void Controller::downloadAndPlay() {
  // Validate and download the reply audio.
  validation::ParsedUrl audioParsed;
  const char* urlErr =
      validation::parseHttpsUrl(pendingAudioUrl_, audioParsed, true);
  if (urlErr != nullptr) {
    logLine("controller: invalid audio URL: %s", urlErr);
    enterState(State::Confused);
    return;
  }

  logLine("controller: downloading reply audio...");
  size_t audioLen = 0;
  protocol::TurnResult res = net_.downloadAudio(
      pendingAudioUrl_, settings::apiKey, playbackBuf_,
      cfg::kPlaybackBufferBytes, audioLen);

  if (res.outcome != protocol::TurnOutcome::Success || audioLen == 0) {
    logLine("controller: audio download failed: %s", res.message);
    enterState(State::Confused);
    return;
  }

  playbackBufBytes_ = audioLen;
  logLine("controller: audio downloaded, %u bytes", playbackBufBytes_);

  // Start playback (async via audio task).
  if (!audio_.playStart(playbackBuf_, playbackBufBytes_, false)) {
    logLine("controller: play start failed");
    enterState(State::Confused);
    return;
  }
}

void Controller::onTap(const TouchEvent& ev) {
  (void)ev;
  switch (state_) {
    case State::Idle:
    case State::Sleeping:
      enterState(State::Listening);
      break;
    case State::Listening:
      // Tap while listening: cancel recording, go back to idle.
      enterState(State::Idle);
      break;
    case State::Speaking:
      // Tap while speaking: interrupt playback.
      audio_.playStop();
      enterState(State::Confused);
      break;
    case State::Auth:
      // Stay in auth; user must reconfigure the API key.
      break;
    default:
      break;
  }
}

void Controller::startRecording() {
  recordWavBytes_ = 0;
  if (!audio_.recordStart()) {
    logLine("controller: record start failed");
    enterState(State::Confused);
  }
}

void Controller::onRecordDone() {
  const audio::RecordResult& r = audio_.recordResult();
  if (!r.ok || r.data == nullptr || r.totalBytes == 0) {
    logLine("controller: record failed: %s",
            r.error ? r.error : "unknown");
    enterState(State::Confused);
    return;
  }

  // Copy recorded WAV from the audio engine's buffer to our buffer.
  if (r.totalBytes > cfg::kRecordBufferBytes) {
    logLine("controller: record WAV too large (%u bytes)", r.totalBytes);
    enterState(State::Confused);
    return;
  }
  memcpy(recordWavBuf_, r.data, r.totalBytes);
  recordWavBytes_ = r.totalBytes;

  uint32_t recordMs = r.dataBytes / (cfg::kCaptureSampleRate * 2u) * 1000u;
  logLine("controller: recorded %u bytes (%u ms)", r.totalBytes, recordMs);

  enterState(State::Thinking);
}

void Controller::startThinking() {
  if (!settings::hasApiKey()) {
    enterState(State::Auth);
    return;
  }

  validation::ParsedUrl base;
  if (validation::parseHttpsUrl(settings::baseUrl, base, false) != nullptr) {
    snprintf(settings::baseUrl, sizeof(settings::baseUrl), "%s",
             cfg::kDefaultBaseUrl);
    if (validation::parseHttpsUrl(settings::baseUrl, base, false) != nullptr) {
      logLine("controller: invalid base URL");
      enterState(State::Confused);
      return;
    }
  }

  protocol::TurnResult res =
      net_.voiceTurn(recordWavBuf_, recordWavBytes_, settings::apiKey, base);
  onNetResult(res);
}

void Controller::onNetResult(const protocol::TurnResult& result) {
  logLine("controller: net result: %s (http=%d state=%s code=%s)",
          protocol::outcomeName(result.outcome), result.httpStatus,
          result.state[0] != '\0' ? result.state : "-",
          result.code[0] != '\0' ? result.code : "-");
  if (result.text[0] != '\0') {
    logLine("controller: text: %s", result.text);
  }

  switch (result.outcome) {
    case protocol::TurnOutcome::Success:
      if (result.audioUrl[0] == '\0') {
        logLine("controller: success but no audio_url");
        enterState(State::Confused);
        return;
      }
      // Store the audio URL for the Speaking state to download.
      snprintf(pendingAudioUrl_, sizeof(pendingAudioUrl_), "%s",
               result.audioUrl);
      enterState(State::Speaking);
      break;
    case protocol::TurnOutcome::Retry:
      if (autoRetryCount_ < cfg::kMaxAutoRetries) {
        ++autoRetryCount_;
        retryWaitUntilMs_ = millis() + result.retryAfterSec * 1000u;
        enterState(State::Retry);
      } else {
        logLine("controller: max retries reached, returning to idle");
        enterState(State::Idle);
      }
      break;
    case protocol::TurnOutcome::QuotaReached:
      enterState(State::Quota);
      break;
    case protocol::TurnOutcome::AuthRequired:
      enterState(State::Auth);
      break;
    case protocol::TurnOutcome::Unavailable:
      enterState(State::Sleeping);
      break;
    case protocol::TurnOutcome::Error:
    default:
      enterState(State::Confused);
      break;
  }
}

void Controller::startSpeaking() {
  // downloadAndPlay() is called from updateState() when in Speaking state.
}

void Controller::onPlayDone() {
  playbackBufBytes_ = 0;
  pendingAudioUrl_[0] = '\0';
  enterState(State::Laugh);
}

void Controller::startConfused() {
  face_.requestMode(FaceMode::Confused);
  nextStateAfterMs_ = millis() + cfg::kConfusedFaceHoldMs;
}

void Controller::startRetry(uint32_t retryAfterSec) {
  retryWaitUntilMs_ = millis() + retryAfterSec * 1000u;
  enterState(State::Retry);
}

void Controller::startQuota() {
  face_.requestMode(FaceMode::Quota);
}

void Controller::startSleeping() {
  face_.requestMode(FaceMode::Sleeping);
}

void Controller::startAuth() {
  face_.requestMode(FaceMode::Auth);
}

void Controller::updateBattery() {
  int32_t sum = 0;
  int valid = 0;
  for (uint8_t i = 0; i < cfg::kBatterySampleCount; ++i) {
    int32_t mv = analogReadMilliVolts(pins::BatteryAdc);
    if (mv >= 100 && mv < 5000) {  // sanity range
      sum += mv * cfg::kBatteryDividerScale;
      ++valid;
    }
  }
  if (valid > 0) {
    batteryMv_ = sum / valid;
    if (batteryMv_ < cfg::kBatteryUnknownMinMv) {
      batteryLow_ = false;  // no battery / float
    } else if (batteryMv_ <= cfg::kBatteryLowMv) {
      batteryLow_ = true;
    } else if (batteryMv_ >= cfg::kBatteryClearMv) {
      batteryLow_ = false;
    }
  }
}

void Controller::updateBacklight() {
  uint16_t duty = cfg::kBacklightDutyActive;

  if (batteryLow_) {
    duty = cfg::kBacklightDutyLowBattery;
  } else if (millis() - lastTouchMs_ > cfg::kBacklightIdleDimMs) {
    duty = cfg::kBacklightDutyDim;
  }

  if (duty != currentBacklight_) {
    currentBacklight_ = duty;
    display_.setBacklight(duty);
  }
}

void Controller::processSerial() {
  while (Serial.available() > 0) {
    int c = Serial.read();
    if (c < 0) {
      break;
    }
    if (c == '\n' || c == '\r') {
      if (serialLineLen_ > 0) {
        serialLine_[serialLineLen_] = '\0';
        handleSerialLine(serialLine_);
        serialLineLen_ = 0;
      }
    } else if (serialLineLen_ < cfg::kSerialLineMax - 1) {
      serialLine_[serialLineLen_] = static_cast<char>(c);
      ++serialLineLen_;
    }
  }
}

bool Controller::handleSerialLine(char* line) {
  char* tokens[16];
  size_t count = tokenize(line, tokens, 16);
  if (count == 0) {
    return true;
  }

  const char* cmd = tokens[0];

  if (strcmp(cmd, "help") == 0) {
    cmdHelp();
  } else if (strcmp(cmd, "status") == 0) {
    cmdStatus();
  } else if (strcmp(cmd, "wifi") == 0) {
    if (count >= 3) {
      cmdWifi(tokens[1], tokens[2]);
    } else {
      logLine("usage: wifi <ssid> <pass>");
    }
  } else if (strcmp(cmd, "apikey") == 0) {
    if (count >= 2) {
      cmdApiKey(tokens[1]);
    } else {
      logLine("usage: apikey <key>");
    }
  } else if (strcmp(cmd, "baseurl") == 0) {
    if (count >= 2) {
      cmdBaseUrl(tokens[1]);
    } else {
      logLine("usage: baseurl <https-url>");
    }
  } else if (strcmp(cmd, "clearwifi") == 0) {
    cmdClearWifi();
  } else if (strcmp(cmd, "clearapikey") == 0) {
    cmdClearApiKey();
  } else if (strcmp(cmd, "clearall") == 0) {
    if (count >= 2 && strcmp(tokens[1], "confirm") == 0) {
      cmdClearAll(nullptr);
    } else {
      logLine("usage: clearall confirm");
    }
  } else if (strcmp(cmd, "reconnect") == 0) {
    cmdReconnect();
  } else if (strcmp(cmd, "time") == 0) {
    cmdTime();
  } else if (strcmp(cmd, "selftest") == 0) {
    cmdSelftest();
  } else if (strcmp(cmd, "tone") == 0) {
    cmdTone();
  } else if (strcmp(cmd, "mictest") == 0) {
    cmdMictest();
  } else if (strcmp(cmd, "reboot") == 0) {
    cmdReboot();
  } else {
    logLine("unknown command: %s", cmd);
    cmdHelp();
  }
  return true;
}

void Controller::cmdHelp() {
  logLine("Commands:");
  logLine("  help            - show this help");
  logLine("  status          - show system status");
  logLine("  wifi <ssid> <pass>  - configure Wi-Fi");
  logLine("  apikey <key>    - configure API key");
  logLine("  baseurl <url>   - configure backend base URL");
  logLine("  clearwifi       - clear Wi-Fi credentials");
  logLine("  clearapikey     - clear API key");
  logLine("  clearall confirm - clear all settings");
  logLine("  reconnect       - reconnect Wi-Fi");
  logLine("  time            - show SNTP time");
  logLine("  selftest        - run self-test");
  logLine("  tone            - play test tone");
  logLine("  mictest         - record and play back");
  logLine("  reboot          - reboot device");
}

void Controller::cmdStatus() {
  logLine("status: state=%s firmware=%s", stateName(state_),
          cfg::kFirmwareVersion);
  logLine("status: wifi=%s api_key=%s base_url=%s",
          settings::hasWifi() ? "configured" : "not configured",
          settings::hasApiKey() ? "configured" : "not configured",
          settings::baseUrl);
  settings::redactPrint("wifi_pass", settings::wifiPassword);
  settings::redactPrint("api_key", settings::apiKey);
  logLine("status: battery=%d mV low=%s", batteryMv_,
          batteryLow_ ? "yes" : "no");
  logLine("status: heap=%lu psram=%lu",
          static_cast<unsigned long>(ESP.getFreeHeap()),
          static_cast<unsigned long>(ESP.getFreePsram()));
  logLine("status: face=%s", faceModeName(face_.currentMode()));
  logLine("status: audio rec=%d play=%d", audio_.isRecording(),
          audio_.isPlaying());
  logLine("status: net tls_ready=%d", net_.tlsReady() ? 1 : 0);
  logLine("status: display flush=%lu fail=%lu",
          static_cast<unsigned long>(display_.flushCount()),
          static_cast<unsigned long>(display_.flushFailures()));
}

void Controller::cmdWifi(char* ssid, char* pass) {
  const char* err = validation::validateSsid(ssid);
  if (err != nullptr) {
    logLine("wifi: %s", err);
    return;
  }
  err = validation::validateWifiPassword(pass);
  if (err != nullptr) {
    logLine("wifi: %s", err);
    return;
  }
  strncpy(settings::wifiSsid, ssid, sizeof(settings::wifiSsid) - 1);
  settings::wifiSsid[sizeof(settings::wifiSsid) - 1] = '\0';
  strncpy(settings::wifiPassword, pass, sizeof(settings::wifiPassword) - 1);
  settings::wifiPassword[sizeof(settings::wifiPassword) - 1] = '\0';
  settings::save();
  logLine("wifi: saved (will reconnect on next loop)");
}

void Controller::cmdApiKey(char* key) {
  const char* err = validation::validateApiKey(key);
  if (err != nullptr) {
    logLine("apikey: %s", err);
    return;
  }
  strncpy(settings::apiKey, key, sizeof(settings::apiKey) - 1);
  settings::apiKey[sizeof(settings::apiKey) - 1] = '\0';
  settings::save();
  logLine("apikey: saved");
}

void Controller::cmdBaseUrl(char* url) {
  const char* err = validation::validateBaseUrl(url);
  if (err != nullptr) {
    logLine("baseurl: %s", err);
    return;
  }
  strncpy(settings::baseUrl, url, sizeof(settings::baseUrl) - 1);
  settings::baseUrl[sizeof(settings::baseUrl) - 1] = '\0';
  settings::save();
  logLine("baseurl: saved");
}

void Controller::cmdClearWifi() {
  settings::clearWifi();
  settings::save();
  logLine("wifi: cleared");
}

void Controller::cmdClearApiKey() {
  settings::clearApiKey();
  settings::save();
  logLine("apikey: cleared");
}

void Controller::cmdClearAll(char* /*confirm*/) {
  settings::clearAll();
  settings::save();
  logLine("all settings cleared");
}

void Controller::cmdReconnect() {
  logLine("wifi: status=%d", WiFi.status());
  WiFi.reconnect();
}

void Controller::cmdTime() {
  time_t now = time(nullptr);
  if (now < static_cast<time_t>(cfg::kMinValidEpoch)) {
    logLine("time: not synced");
  } else {
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", gmtime(&now));
    logLine("time: %s", buf);
  }
}

void Controller::cmdSelftest() {
  logLine("selftest: starting...");
  logLine("selftest: psram=%s",
          psramFound() ? "found" : "NOT FOUND");
  logLine("selftest: display ready=%s",
          display_.ready() ? "yes" : "no");
  logLine("selftest: touch chip=%s",
          touch_.chipPresent() ? "present" : "not present");
  logLine("selftest: net tls=%s", net_.tlsReady() ? "ready" : "not ready");
  logLine("selftest: done");
}

void Controller::cmdTone() {
  audio_.tone(cfg::kTestToneHz, cfg::kTestToneMs, cfg::kTestToneVolumeQ15);
  logLine("tone: playing %u Hz for %u ms", cfg::kTestToneHz,
          cfg::kTestToneMs);
}

void Controller::cmdMictest() {
  audio_.mictest(cfg::kMicTestMs);
  logLine("mictest: record/playback %u ms", cfg::kMicTestMs);
}

void Controller::cmdReboot() {
  logLine("reboot: rebooting...");
  delay(100);
  ESP.restart();
}

const char* Controller::stateName() const {
  return stateName(state_);
}
