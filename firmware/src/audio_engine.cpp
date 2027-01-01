#include "audio_engine.h"

#include <Arduino.h>
#include <driver/i2s_std.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "board_pins.h"
#include "config.h"
#include "log.h"

namespace audio {

// ---------------------------------------------------------------------------
// ISR callback for TX sent-byte drain tracking.
// ---------------------------------------------------------------------------

namespace {

std::atomic<uint32_t> gTxSentBytes{0};

bool IRAM_ATTR onTxSent(i2s_chan_handle_t handle, i2s_event_data_t* event,
                        void* user_ctx) {
  if (event != nullptr && user_ctx != nullptr) {
    std::atomic<uint32_t>* counter =
        static_cast<std::atomic<uint32_t>*>(user_ctx);
    counter->fetch_add(static_cast<uint32_t>(event->size),
                       std::memory_order_relaxed);
  }
  return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// AudioEngine
// ---------------------------------------------------------------------------

AudioEngine::AudioEngine() = default;

AudioEngine::~AudioEngine() {
  if (taskHandle_ != nullptr) {
    Cmd shutdown = Cmd::Shutdown;
    xQueueSend(cmdQueue_, &shutdown, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  if (recordBuffer_ != nullptr) {
    heap_caps_free(recordBuffer_);
    recordBuffer_ = nullptr;
  }
  if (playbackBuffer_ != nullptr) {
    heap_caps_free(playbackBuffer_);
    playbackBuffer_ = nullptr;
  }
  releaseChannels();
}

bool AudioEngine::begin() {
  if (begun_) {
    return true;
  }

  cmdQueue_ = xQueueCreate(cfg::kAudioQueueDepth, sizeof(Cmd));
  eventQueue_ = xQueueCreate(cfg::kAudioEventQueueDepth, sizeof(Event));
  if (cmdQueue_ == nullptr || eventQueue_ == nullptr) {
    logLine("audio: queue creation failed");
    return false;
  }

  BaseType_t ok = xTaskCreatePinnedToCore(
      taskEntry, "audio", cfg::kAudioTaskStack, this,
      cfg::kAudioTaskPriority, &taskHandle_, cfg::kAudioTaskCore);
  if (ok != pdPASS) {
    logLine("audio: task creation failed");
    return false;
  }

  begun_ = true;
  logLine("audio: engine started");
  return true;
}

void AudioEngine::taskEntry(void* arg) {
  static_cast<AudioEngine*>(arg)->run();
}

void AudioEngine::run() {
  for (;;) {
    Cmd cmd = Cmd::None;
    if (xQueueReceive(cmdQueue_, &cmd, portMAX_DELAY) != pdTRUE) {
      continue;
    }

    switch (cmd) {
      case Cmd::RecordStart:
        handleRecordStart();
        break;
      case Cmd::RecordStop:
        handleRecordStop();
        break;
      case Cmd::PlayStart:
        handlePlayStart(playPayload_, playPayloadBytes_, true);
        break;
      case Cmd::PlayStop:
        handlePlayStop();
        break;
      case Cmd::Tone:
        // Tone parameters are passed via playPayload_ (hz) and playPayloadBytes_ (ms).
        handleTone(*reinterpret_cast<uint32_t*>(playPayload_),
                   playPayloadBytes_, cfg::kTestToneVolumeQ15);
        break;
      case Cmd::MicTest:
        handleMicTest(playPayloadBytes_);
        break;
      case Cmd::Shutdown:
        releaseChannels();
        return;
      default:
        break;
    }
  }
}

void AudioEngine::postEvent(Event ev) {
  if (eventQueue_ != nullptr) {
    xQueueSend(eventQueue_, &ev, 0);
  }
}

bool AudioEngine::pollEvent(Event& out, uint32_t timeoutMs) {
  if (eventQueue_ == nullptr) {
    return false;
  }
  return xQueueReceive(eventQueue_, &out, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

bool AudioEngine::recordStart() {
  if (recording_.load() || playing_.load()) {
    return false;
  }
  Cmd cmd = Cmd::RecordStart;
  return xQueueSend(cmdQueue_, &cmd, 0) == pdPASS;
}

bool AudioEngine::recordStop() {
  if (!recording_.load()) {
    return false;
  }
  Cmd cmd = Cmd::RecordStop;
  return xQueueSend(cmdQueue_, &cmd, 0) == pdPASS;
}

bool AudioEngine::playStart(const uint8_t* wavData, size_t wavBytes,
                            bool copy) {
  if (playing_.load() || recording_.load()) {
    return false;
  }
  if (wavData == nullptr || wavBytes == 0) {
    return false;
  }
  if (copy) {
    if (playbackBuffer_ == nullptr) {
      playbackBuffer_ = static_cast<uint8_t*>(heap_caps_malloc(
          cfg::kPlaybackBufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (playbackBuffer_ == nullptr) {
        return false;
      }
    }
    if (wavBytes > cfg::kPlaybackBufferBytes) {
      return false;
    }
    memcpy(playbackBuffer_, wavData, wavBytes);
    playPayload_ = playbackBuffer_;
  } else {
    playPayload_ = const_cast<uint8_t*>(wavData);
  }
  playPayloadBytes_ = wavBytes;
  Cmd cmd = Cmd::PlayStart;
  return xQueueSend(cmdQueue_, &cmd, 0) == pdPASS;
}

bool AudioEngine::playStop() {
  if (!playing_.load()) {
    return false;
  }
  Cmd cmd = Cmd::PlayStop;
  return xQueueSend(cmdQueue_, &cmd, 0) == pdPASS;
}

bool AudioEngine::tone(uint32_t hz, uint32_t ms, int32_t volumeQ15) {
  if (playing_.load() || recording_.load()) {
    return false;
  }
  // Pass hz in playPayload_ and ms in playPayloadBytes_.
  *reinterpret_cast<uint32_t*>(playPayload_) = hz;
  playPayloadBytes_ = ms;
  // volume is passed as a fixed param; ignore for now (use kTestToneVolumeQ15).
  Cmd cmd = Cmd::Tone;
  return xQueueSend(cmdQueue_, &cmd, 0) == pdPASS;
}

bool AudioEngine::mictest(uint32_t ms) {
  if (playing_.load() || recording_.load()) {
    return false;
  }
  playPayloadBytes_ = ms;
  Cmd cmd = Cmd::MicTest;
  return xQueueSend(cmdQueue_, &cmd, 0) == pdPASS;
}

// ---------------------------------------------------------------------------
// Command handlers (run on the audio task).
// ---------------------------------------------------------------------------

void AudioEngine::handleRecordStart() {
  recording_.store(true);
  recordResult_ = RecordResult();

  if (!setupRxChannel(cfg::kCaptureSampleRate)) {
    recording_.store(false);
    recordResult_.ok = false;
    recordResult_.error = "rx setup failed";
    postEvent(Event::RecordDone);
    return;
  }

  bool ok = recordLoop(cfg::kMaxRecordSeconds * 1000u);

  releaseRxChannel();
  recording_.store(false);

  if (!ok) {
    postEvent(Event::RecordDone);
    return;
  }

  postEvent(Event::RecordDone);
}

void AudioEngine::handleRecordStop() {
  // The recordLoop checks recording_ on each iteration; setting it false
  // causes the loop to exit on the next chunk boundary.
  recording_.store(false);
}

void AudioEngine::handlePlayStart(const uint8_t* wavData, size_t wavBytes,
                                  bool copy) {
  (void)copy;  // copy already handled by playStart() before enqueueing.

  playing_.store(true);
  playResult_ = PlayResult();

  wav::WavInfo info;
  wav::ParseError err = wav::parseHeader(wavData, wavBytes, info);
  if (err != wav::ParseError::None) {
    playing_.store(false);
    playResult_.ok = false;
    playResult_.error = wav::errorString(err);
    postEvent(Event::PlayDone);
    return;
  }

  const uint8_t* pcmData = wavData + info.dataOffset;
  uint32_t pcmBytes = info.dataBytes;

  bool ok = playLoop(info, pcmData, pcmBytes);

  releaseTxChannel();
  playing_.store(false);

  postEvent(Event::PlayDone);
}

void AudioEngine::handlePlayStop() {
  playing_.store(false);
}

void AudioEngine::handleTone(uint32_t hz, uint32_t ms, int32_t volumeQ15) {
  playing_.store(true);
  playResult_ = PlayResult();

  if (!setupTxChannel(cfg::kToneSampleRate)) {
    playing_.store(false);
    playResult_.error = "tx setup failed";
    postEvent(Event::PlayDone);
    return;
  }

  // Preload a small buffer.
  i2s_channel_enable(txHandle_);

  // Generate sine wave and write in chunks.
  const uint32_t sampleRate = cfg::kToneSampleRate;
  const uint32_t framesPerChunk = cfg::kPlaybackChunkFrames;
  const uint32_t chunkBytes = framesPerChunk * 4;  // stereo 16-bit
  int16_t stereoBuf[cfg::kPlaybackChunkFrames * 2];

  double phase = 0.0;
  double phaseStep = 2.0 * 3.14159265358979323846 * static_cast<double>(hz) /
                   static_cast<double>(sampleRate);
  uint32_t totalSamples = sampleRate * ms / 1000;
  uint32_t writtenSamples = 0;

  gTxSentBytes.store(0, std::memory_order_relaxed);

  while (playing_.load() && writtenSamples < totalSamples) {
    uint32_t thisChunk = totalSamples - writtenSamples;
    if (thisChunk > framesPerChunk) {
      thisChunk = framesPerChunk;
    }

    for (uint32_t i = 0; i < thisChunk; ++i) {
      int16_t s = static_cast<int16_t>(
          12000.0 * sin(phase));  // ~0.37 amplitude
      phase += phaseStep;
      stereoBuf[i * 2] = applyVolumeQ15(s, volumeQ15);
      stereoBuf[i * 2 + 1] = stereoBuf[i * 2];
    }

    size_t bytesWritten = 0;
    i2s_channel_write(txHandle_, stereoBuf, thisChunk * 4, &bytesWritten,
                      cfg::kI2sWriteTimeoutMs);
    writtenSamples += thisChunk;
  }

  waitForDrain(writtenSamples * 4, cfg::kAudioDrainTimeoutMs);
  releaseTxChannel();
  playing_.store(false);
  postEvent(Event::PlayDone);
}

void AudioEngine::handleMicTest(uint32_t ms) {
  // Record for ms, then play back.
  recordStart();

  // Wait for record to finish (or timeout).
  Event ev;
  uint32_t deadline = millis() + ms + 5000;
  while (millis() < deadline) {
    if (pollEvent(ev, 100)) {
      if (ev == Event::RecordDone) {
        break;
      }
    }
  }

  if (recordResult_.ok && recordResult_.totalBytes > 0) {
    playStart(recordBuffer_, recordResult_.totalBytes, true);
  }
}

// ---------------------------------------------------------------------------
// I2S channel setup / teardown.
// ---------------------------------------------------------------------------

bool AudioEngine::setupRxChannel(uint32_t sampleRateHz) {
  releaseRxChannel();

  i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(
      I2S_NUM_0, I2S_ROLE_MASTER);
  chanCfg.dma_desc_num = cfg::kAudioDmaDescs;
  chanCfg.dma_frame_num = cfg::kAudioDmaFrames;

  esp_err_t err =
      i2s_new_channel(&chanCfg, nullptr, &rxHandle_);
  if (err != ESP_OK) {
    logLine("audio: i2s_new_channel RX failed: %d", static_cast<int>(err));
    rxHandle_ = nullptr;
    return false;
  }

  i2s_std_clk_config_t clkCfg = I2S_STD_CLK_DEFAULT_CONFIG(sampleRateHz);
  i2s_std_slot_config_t slotCfg =
      I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                          I2S_SLOT_MODE_MONO);
  slotCfg.slot_mask = I2S_STD_SLOT_LEFT;  // mic is on left channel

  i2s_std_gpio_config_t gpioCfg = {};
  gpioCfg.mclk = GPIO_NUM_NC;
  gpioCfg.bclk = static_cast<gpio_num_t>(pins::MicSck);
  gpioCfg.ws = static_cast<gpio_num_t>(pins::MicWs);
  gpioCfg.dout = GPIO_NUM_NC;
  gpioCfg.din = static_cast<gpio_num_t>(pins::MicSd);

  i2s_std_config_t stdCfg = {};
  stdCfg.clk_cfg = clkCfg;
  stdCfg.slot_cfg = slotCfg;
  stdCfg.gpio_cfg = gpioCfg;

  err = i2s_channel_init_std_mode(rxHandle_, &stdCfg);
  if (err != ESP_OK) {
    logLine("audio: i2s_channel_init_std_mode RX failed: %d",
            static_cast<int>(err));
    releaseRxChannel();
    return false;
  }

  err = i2s_channel_enable(rxHandle_);
  if (err != ESP_OK) {
    logLine("audio: i2s_channel_enable RX failed: %d",
            static_cast<int>(err));
    releaseRxChannel();
    return false;
  }

  return true;
}

bool AudioEngine::setupTxChannel(uint32_t sampleRateHz) {
  releaseTxChannel();
  gTxSentBytes.store(0, std::memory_order_relaxed);

  i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(
      I2S_NUM_1, I2S_ROLE_MASTER);
  chanCfg.dma_desc_num = cfg::kAudioDmaDescs;
  chanCfg.dma_frame_num = cfg::kAudioDmaFrames;
  chanCfg.auto_clear_after_cb = true;

  esp_err_t err =
      i2s_new_channel(&chanCfg, &txHandle_, nullptr);
  if (err != ESP_OK) {
    logLine("audio: i2s_new_channel TX failed: %d", static_cast<int>(err));
    txHandle_ = nullptr;
    return false;
  }

  i2s_std_clk_config_t clkCfg = I2S_STD_CLK_DEFAULT_CONFIG(sampleRateHz);
  i2s_std_slot_config_t slotCfg =
      I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                          I2S_SLOT_MODE_STEREO);
  // Stereo: both slots (default from macro).

  i2s_std_gpio_config_t gpioCfg = {};
  gpioCfg.mclk = GPIO_NUM_NC;
  gpioCfg.bclk = static_cast<gpio_num_t>(pins::SpkBclk);
  gpioCfg.ws = static_cast<gpio_num_t>(pins::SpkLrc);
  gpioCfg.dout = static_cast<gpio_num_t>(pins::SpkDin);
  gpioCfg.din = GPIO_NUM_NC;

  i2s_std_config_t stdCfg = {};
  stdCfg.clk_cfg = clkCfg;
  stdCfg.slot_cfg = slotCfg;
  stdCfg.gpio_cfg = gpioCfg;

  err = i2s_channel_init_std_mode(txHandle_, &stdCfg);
  if (err != ESP_OK) {
    logLine("audio: i2s_channel_init_std_mode TX failed: %d",
            static_cast<int>(err));
    releaseTxChannel();
    return false;
  }

  i2s_event_callbacks_t cbs = {};
  cbs.on_sent = onTxSent;
  err = i2s_channel_register_event_callback(txHandle_, &cbs,
                                            &gTxSentBytes);
  if (err != ESP_OK) {
    logLine("audio: i2s_channel_register_event_callback TX failed: %d",
            static_cast<int>(err));
    releaseTxChannel();
    return false;
  }

  return true;
}

void AudioEngine::releaseRxChannel() {
  if (rxHandle_ != nullptr) {
    i2s_channel_disable(rxHandle_);
    i2s_del_channel(rxHandle_);
    rxHandle_ = nullptr;
  }
}

void AudioEngine::releaseTxChannel() {
  if (txHandle_ != nullptr) {
    i2s_channel_disable(txHandle_);
    i2s_del_channel(txHandle_);
    txHandle_ = nullptr;
  }
  gTxSentBytes.store(0, std::memory_order_relaxed);
}

void AudioEngine::releaseChannels() {
  releaseRxChannel();
  releaseTxChannel();
}

// ---------------------------------------------------------------------------
// Recording loop.
// ---------------------------------------------------------------------------

bool AudioEngine::recordLoop(uint32_t maxMs) {
  if (recordBuffer_ == nullptr) {
    recordBuffer_ = static_cast<uint8_t*>(heap_caps_malloc(
        cfg::kRecordBufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (recordBuffer_ == nullptr) {
      recordResult_.error = "record buffer alloc failed";
      return false;
    }
  }

  uint32_t* readBuf32 =
      static_cast<uint32_t*>(alloca(cfg::kCaptureChunkSamples * sizeof(int32_t)));
  int16_t* convertBuf =
      static_cast<int16_t*>(alloca(cfg::kCaptureChunkSamples * sizeof(int16_t)));

  uint32_t startMs = millis();
  uint32_t pcmBytes = 0;
  uint32_t samplesDiscarded = 0;
  bool discardDone = false;
  uint8_t consecutiveTimeouts = 0;

  while (recording_.load()) {
    uint32_t elapsed = millis() - startMs;
    if (elapsed >= maxMs) {
      break;
    }

    size_t bytesRead = 0;
    esp_err_t err = i2s_channel_read(rxHandle_, readBuf32,
                                     cfg::kCaptureChunkSamples * sizeof(int32_t),
                                     &bytesRead, cfg::kI2sReadTimeoutMs);

    if (err == ESP_ERR_TIMEOUT) {
      ++consecutiveTimeouts;
      if (consecutiveTimeouts >= cfg::kMaxConsecutiveReadTimeouts) {
        recordResult_.error = "mic read timeout";
        return false;
      }
      continue;
    }
    if (err != ESP_OK) {
      recordResult_.error = "mic read failed";
      return false;
    }
    consecutiveTimeouts = 0;

    uint32_t samplesRead = static_cast<uint32_t>(bytesRead) / sizeof(int32_t);
    if (samplesRead == 0) {
      continue;
    }

    // Discard the first kMicDiscardSamples to let the mic settle.
    if (!discardDone) {
      uint32_t keep = 0;
      if (samplesDiscarded + samplesRead > cfg::kMicDiscardSamples) {
        keep = samplesDiscarded + samplesRead - cfg::kMicDiscardSamples;
        discardDone = true;
      }
      samplesDiscarded += samplesRead;
      if (!discardDone) {
        continue;
      }
      // Only convert the kept portion of this chunk.
      samplesRead = keep;
    }

    // Check remaining record buffer space.
    uint32_t maxSamples =
        (cfg::kRecordBufferBytes - cfg::kWavHeaderBytes - pcmBytes) /
        sizeof(int16_t);
    if (samplesRead > maxSamples) {
      samplesRead = maxSamples;
    }
    if (samplesRead == 0) {
      break;  // buffer full
    }

    int16_t* pcmDst =
        reinterpret_cast<int16_t*>(recordBuffer_ + cfg::kWavHeaderBytes +
                                   pcmBytes);
    convertMicBlock(reinterpret_cast<const int32_t*>(readBuf32), pcmDst,
                    samplesRead, cfg::kMicGainShift);
    pcmBytes += samplesRead * sizeof(int16_t);
  }

  // Minimum recording length check.
  uint32_t recordMs =
      pcmBytes / (cfg::kCaptureSampleRate * sizeof(int16_t)) * 1000u;
  if (recordMs < cfg::kMinRecordMs) {
    recordResult_.error = "recording too short";
    return false;
  }

  // Write WAV header now that we know the data size.
  wav::writeHeader(recordBuffer_, pcmBytes, cfg::kCaptureSampleRate, 1, 16);

  recordResult_.ok = true;
  recordResult_.sampleRate = cfg::kCaptureSampleRate;
  recordResult_.dataBytes = pcmBytes;
  recordResult_.totalBytes = cfg::kWavHeaderBytes + pcmBytes;
  recordResult_.data = recordBuffer_;
  return true;
}

// ---------------------------------------------------------------------------
// Playback loop.
// ---------------------------------------------------------------------------

bool AudioEngine::playLoop(const wav::WavInfo& info, const uint8_t* pcmData,
                           uint32_t pcmBytes) {
  if (!setupTxChannel(info.sampleRate)) {
    playResult_.error = "tx setup failed";
    return false;
  }

  // Preload the first chunk into the DMA buffer before enabling.
  size_t preloadBytes = 0;
  size_t preloadSize = pcmBytes > 4096 ? 4096 : pcmBytes;
  i2s_channel_preload_data(txHandle_, pcmData, preloadSize, &preloadBytes);

  i2s_channel_enable(txHandle_);

  // Ramp parameters (10 ms ramp at start and end).
  uint32_t rampSamples =
      info.sampleRate * cfg::kPlaybackRampMs / 1000u;
  if (rampSamples == 0) rampSamples = 1;

  const uint32_t framesPerChunk = cfg::kPlaybackChunkFrames;
  const uint32_t chunkBytesMono = framesPerChunk * sizeof(int16_t);
  const uint32_t chunkBytesStereo = framesPerChunk * 2 * sizeof(int16_t);

  // Working buffers (stack).
  int16_t* monoBuf =
      static_cast<int16_t*>(alloca(framesPerChunk * sizeof(int16_t)));
  int16_t* stereoBuf =
      static_cast<int16_t*>(alloca(framesPerChunk * 2 * sizeof(int16_t)));

  uint32_t written = 0;
  uint32_t rampUpRemaining = rampSamples;
  bool rampingUp = rampSamples > 0;

  gTxSentBytes.store(0, std::memory_order_relaxed);

  while (playing_.load() && written < pcmBytes) {
    uint32_t remaining = pcmBytes - written;
    uint32_t thisByteCount = remaining < chunkBytesMono ? remaining : chunkBytesMono;
    uint32_t frames = thisByteCount / sizeof(int16_t);
    if (frames == 0) break;

    // Read PCM data (mono or stereo from file).
    memcpy(monoBuf, pcmData + written, thisByteCount);

    // Apply volume.
    uint32_t sampleCount = frames * info.channels;
    for (uint32_t i = 0; i < sampleCount; ++i) {
      monoBuf[i] = applyVolumeQ15(monoBuf[i], cfg::kPlaybackVolumeQ15);
    }

    // Apply ramp-up at start.
    if (rampingUp && rampUpRemaining > 0) {
      for (uint32_t i = 0; i < sampleCount; ++i) {
        float ramp = 1.0f -
                     static_cast<float>(rampUpRemaining) /
                         static_cast<float>(rampSamples);
        if (ramp < 0.0f) ramp = 0.0f;
        if (ramp > 1.0f) ramp = 1.0f;
        int32_t v = static_cast<int32_t>(monoBuf[i]) * ramp;
        monoBuf[i] = static_cast<int16_t>(v);
        --rampUpRemaining;
      }
      if (rampUpRemaining == 0) {
        rampingUp = false;
      }
    }

    // Duplicate mono to stereo if needed.
    uint32_t writeBytes;
    if (info.channels == 1) {
      duplicateMonoToStereo(monoBuf, stereoBuf, frames);
      writeBytes = frames * 2 * sizeof(int16_t);
    } else {
      writeBytes = frames * 2 * sizeof(int16_t);  // already stereo
    }

    size_t bytesWritten = 0;
    esp_err_t err = i2s_channel_write(txHandle_, stereoBuf, writeBytes,
                                      &bytesWritten, cfg::kI2sWriteTimeoutMs);
    if (err != ESP_OK) {
      playResult_.error = "i2s write failed";
      releaseTxChannel();
      return false;
    }
    written += thisByteCount;
  }

  // Wait for the TX DMA to finish sending everything.
  waitForDrain(written, cfg::kAudioDrainTimeoutMs);

  releaseTxChannel();

  playResult_.ok = true;
  playResult_.sampleRate = info.sampleRate;
  playResult_.durationMs =
      pcmBytes / (info.sampleRate * info.blockAlign) * 1000u;
  return true;
}

// ---------------------------------------------------------------------------
// TX drain helper.
// ---------------------------------------------------------------------------

bool AudioEngine::waitForDrain(uint32_t totalWritten, uint32_t timeoutMs) {
  if (totalWritten == 0) {
    return true;
  }
  uint32_t startMs = millis();
  while (gTxSentBytes.load(std::memory_order_relaxed) < totalWritten) {
    if (millis() - startMs > timeoutMs) {
      return false;
    }
    delay(1);
  }
  return true;
}

}  // namespace audio
