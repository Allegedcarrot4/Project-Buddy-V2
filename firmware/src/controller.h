// Application controller: state machine that ties the display, face,
// touch, audio, network and settings together.
//
// Runs on core 1 (same core as the Arduino loop) and is driven from loop().
// State transitions map backend outcomes to RoboEyes looks per the design:
//   Idle -> Listening (tap) -> Thinking (upload) -> Speaking (playback)
//   Speaking -> Laugh (~1s) -> Idle
//   Errors -> Confused (~1.1s) -> Idle
//   Retry (max 2) -> Quota / Auth / Unavailable -> Sleeping (tap to wake)
#pragma once

#include <stdint.h>

#include "audio_engine.h"
#include "config.h"
#include "display_driver.h"
#include "face_controller.h"
#include "net_client.h"
#include "settings.h"
#include "touch_axs5106l.h"

class Controller {
 public:
  enum class State : uint8_t {
    Idle,
    Listening,
    Thinking,
    Speaking,
    Laugh,
    Confused,
    Retry,
    Quota,
    Sleeping,
    Auth,
  };

  Controller(DisplayDriver& display, FaceController& face,
             audio::AudioEngine& audio, NetClient& net,
             TouchAxs5106l& touch);
  ~Controller();

  Controller(const Controller&) = delete;
  Controller& operator=(const Controller&) = delete;

  // Initialises all subsystems (NVS, Wi-Fi, SNTP/TLS).  Call from setup().
  bool begin();

  // Main loop iteration.  Call repeatedly from Arduino loop().
  void loop();

  // Serial console command line handler.  Returns true if the line was
  // handled as a command.
  bool handleSerialLine(char* line);

  // Current state (for logging / status).
  const char* stateName() const;

 private:
  static const char* stateName(State s);

  // ---- State transitions ----
  void enterState(State newState);
  void updateState(uint32_t now);
  void onTap(const TouchEvent& ev);
  void onRecordDone();
  void onPlayDone();
  void onNetResult(const protocol::TurnResult& result);

  // ---- Actions ----
  void startRecording();
  void startThinking();
  void startSpeaking();
  void downloadAndPlay();
  void startConfused();
  void startRetry(uint32_t retryAfterSec);
  void startQuota();
  void startSleeping();
  void startAuth();

  // ---- Subsystem helpers ----
  void updateBattery();
  void updateBacklight();
  void processSerial();
  void logStatus();

  // ---- Serial commands ----
  void cmdHelp();
  void cmdStatus();
  void cmdWifi(char* ssid, char* pass);
  void cmdApiKey(char* key);
  void cmdBaseUrl(char* url);
  void cmdClearWifi();
  void cmdClearApiKey();
  void cmdClearAll(char* confirm);
  void cmdReconnect();
  void cmdTime();
  void cmdSelftest();
  void cmdTone();
  void cmdMictest();
  void cmdReboot();

  // ---- Dependencies ----
  DisplayDriver& display_;
  FaceController& face_;
  audio::AudioEngine& audio_;
  NetClient& net_;
  TouchAxs5106l& touch_;

  // ---- State ----
  State state_ = State::Idle;
  uint32_t stateEnteredMs_ = 0;
  uint32_t nextStateAfterMs_ = 0;  // for auto-transitions (Laugh/Confused)
  uint8_t autoRetryCount_ = 0;      // 0..kMaxAutoRetries
  uint32_t retryWaitUntilMs_ = 0;

  // Audio buffers (PSRAM).
  uint8_t* recordWavBuf_ = nullptr;   // latest recorded WAV (copy)
  size_t recordWavBytes_ = 0;
  uint8_t* playbackBuf_ = nullptr;    // downloaded reply WAV
  size_t playbackBufBytes_ = 0;

  // Audio URL of the latest successful reply (for Speaking state download).
  char pendingAudioUrl_[cfg::kMaxAudioUrlLen + 1] = {};

  // Battery.
  uint32_t lastBatteryMs_ = 0;
  int32_t batteryMv_ = 0;
  bool batteryLow_ = false;

  // Backlight idle.
  uint32_t lastTouchMs_ = 0;
  uint16_t currentBacklight_ = 0;

  // Serial line buffer.
  char serialLine_[cfg::kSerialLineMax];
  size_t serialLineLen_ = 0;

  bool begun_ = false;
};
