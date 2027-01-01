// Audio engine: INMP441 capture + MAX98357A playback via ESP-IDF I2S std API.
//
// RX channel (I2S_NUM_0): 16 kHz, 32-bit Philips slots, mono (left slot only).
// TX channel (I2S_NUM_1): 16-bit stereo slots, mono PCM duplicated L+R.
// Runs a dedicated FreeRTOS task on core 1 that owns both I2S channels and
// serialises record/play/tone/mictest commands via a command queue.  Events
// (record done, play done, error) are posted back on an event queue.
//
// Pure conversion helpers (mic sample -> int16, WAV header encode/decode) are
// dependency-free and host-testable.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include <driver/i2s_std.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "audio_convert.h"
#include "config.h"
#include "wav_utils.h"

namespace audio {

// Commands sent from the controller task to the audio task.
enum class Cmd : uint8_t {
  None = 0,
  RecordStart,
  RecordStop,
  PlayStart,
  PlayStop,
  Tone,
  MicTest,
  Shutdown,
};

// Events posted from the audio task back to the controller task.
enum class Event : uint8_t {
  None = 0,
  RecordDone,   // payload: WAV bytes available in record buffer
  PlayDone,     // playback finished
  Error,        // audio error occurred
};

// Record result: populated after RecordDone.
struct RecordResult {
  bool ok = false;
  uint32_t sampleRate = 0;
  uint32_t dataBytes = 0;   // PCM data bytes (excl. WAV header)
  uint32_t totalBytes = 0;  // WAV file bytes (header + data)
  const uint8_t* data = nullptr;  // pointer to WAV data in recordBuffer_
  const char* error = nullptr;
};

// Play result: populated after PlayDone/PlayStart.
struct PlayResult {
  bool ok = false;
  uint32_t sampleRate = 0;
  uint32_t durationMs = 0;
  const char* error = nullptr;
};

// AudioEngine: I2S + FreeRTOS task.  Not host-testable (depends on ESP-IDF).
class AudioEngine {
 public:
  AudioEngine();
  ~AudioEngine();

  AudioEngine(const AudioEngine&) = delete;
  AudioEngine& operator=(const AudioEngine&) = delete;

  // Allocates PSRAM buffers, configures I2S RX/TX, creates the audio task and
  // queues.  Call once from setup() before any command.
  bool begin();

  // ---- Command interface (callable from controller task) ----

  // Starts recording to the internal PSRAM WAV buffer.  Returns false if
  // already recording or buffers are not allocated.
  bool recordStart();

  // Stops recording.  The recorded WAV is available via recordResult() after
  // the RecordDone event arrives.  Returns false if not recording.
  bool recordStop();

  // Starts playback of a WAV file in memory.  `wavData` must remain valid
  // until PlayDone arrives (or copy=true to duplicate into PSRAM).
  bool playStart(const uint8_t* wavData, size_t wavBytes, bool copy = true);

  // Stops playback with a 5 ms fade-out.  Returns false if not playing.
  bool playStop();

  // Plays a test tone: hz for ms at volumeQ15.
  bool tone(uint32_t hz, uint32_t ms, int32_t volumeQ15);

  // Records for ms then plays it back (mic/speaker loopback test).
  bool mictest(uint32_t ms);

  // ---- State queries ----

  bool isRecording() const { return recording_.load(); }
  bool isPlaying() const { return playing_.load(); }

  const RecordResult& recordResult() const { return recordResult_; }
  const PlayResult& playResult() const { return playResult_; }

  // Pointer to the recorded WAV data (valid until next recordStart).
  const uint8_t* recordData() const { return recordBuffer_; }
  size_t recordDataSize() const { return recordResult_.totalBytes; }

  // Queues (for the controller to receive events).
  QueueHandle_t cmdQueue() const { return cmdQueue_; }
  QueueHandle_t eventQueue() const { return eventQueue_; }

  // Process one event (blocking up to timeoutMs).  Returns true if an event
  // was received.  Call from the controller task.
  bool pollEvent(Event& out, uint32_t timeoutMs = 100);

 private:
  static void taskEntry(void* arg);
  void run();

  // Command handlers (run on the audio task).
  void handleRecordStart();
  void handleRecordStop();
  void handlePlayStart(const uint8_t* wavData, size_t wavBytes, bool copy);
  void handlePlayStop();
  void handleTone(uint32_t hz, uint32_t ms, int32_t volumeQ15);
  void handleMicTest(uint32_t ms);

  // I2S channel setup.
  bool setupRxChannel(uint32_t sampleRateHz);
  bool setupTxChannel(uint32_t sampleRateHz);
  void releaseRxChannel();
  void releaseTxChannel();
  void releaseChannels();

  // Recording loop: reads I2S RX, converts, writes WAV.
  bool recordLoop(uint32_t maxMs);
  // Playback loop: reads WAV buffer, writes I2S TX with drain.
  bool playLoop(const wav::WavInfo& info, const uint8_t* pcmData,
                uint32_t pcmBytes);

  // TX drain: wait until the sent-byte counter reaches totalWritten.
  bool waitForDrain(uint32_t totalWritten, uint32_t timeoutMs);

  // Event posting (non-blocking, drop if full).
  void postEvent(Event ev);

  i2s_chan_handle_t rxHandle_ = nullptr;
  i2s_chan_handle_t txHandle_ = nullptr;
  QueueHandle_t cmdQueue_ = nullptr;
  QueueHandle_t eventQueue_ = nullptr;
  TaskHandle_t taskHandle_ = nullptr;

  // PSRAM buffers.
  uint8_t* recordBuffer_ = nullptr;   // WAV file: header + PCM
  uint8_t* playbackBuffer_ = nullptr; // WAV file copy (when copy=true)

  // Command payload for PlayStart (copied into playbackBuffer_ when needed).
  uint8_t* playPayload_ = nullptr;
  size_t playPayloadBytes_ = 0;

  std::atomic<bool> recording_{false};
  std::atomic<bool> playing_{false};
  RecordResult recordResult_;
  PlayResult playResult_;

  bool begun_ = false;
};

}  // namespace audio
