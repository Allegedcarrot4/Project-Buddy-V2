// Compile-time configuration for the Project Buddy V2 board firmware.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifndef BUDDY_FIRMWARE_VERSION
#define BUDDY_FIRMWARE_VERSION "1.0.0"
#endif

namespace cfg {

constexpr char kFirmwareVersion[] = BUDDY_FIRMWARE_VERSION;
constexpr char kDefaultBaseUrl[] = "https://project-buddy-v2.fly.dev";

// ---------------------------------------------------------------------------
// Serial console (native USB Serial/JTAG CDC, 115200 baud on host side)
// ---------------------------------------------------------------------------
constexpr uint32_t kSerialBaud = 115200;
constexpr uint32_t kSerialBootWaitMs = 1200;  // bounded wait for USB host
constexpr size_t kSerialLineMax = 512;

// ---------------------------------------------------------------------------
// Display and RoboEyes face
// ---------------------------------------------------------------------------
constexpr int16_t kDisplayWidth = 320;
constexpr int16_t kDisplayHeight = 172;
constexpr uint32_t kDisplaySpiHz = 40000000;
constexpr uint32_t kBacklightPwmHz = 5000;
constexpr uint8_t kBacklightPwmBits = 10;
constexpr uint16_t kBacklightDutyMax = (1u << kBacklightPwmBits) - 1;  // 1023
constexpr uint16_t kBacklightDutyActive = kBacklightDutyMax;            // 100 %
constexpr uint16_t kBacklightDutyDim = 64;  // ~6 %, wakes on touch
constexpr uint32_t kBacklightIdleDimMs = 30000;

constexpr uint8_t kFaceFps = 30;
constexpr uint32_t kFaceTaskStack = 8192;
constexpr uint32_t kFaceLoopDelayMs = 5;
constexpr uint8_t kFaceTaskPriority = 2;
constexpr uint8_t kFaceTaskCore = 0;
// SPI flush bounce buffers (internal DMA-capable RAM).
constexpr size_t kDisplayFlushChunkBytes = 8192;
constexpr uint32_t kDisplayFlushTimeoutMs = 1000;
constexpr uint16_t kBacklightDutyLowBattery = 320;  // ~31 % when battery is low

// RoboEyes geometry tuned for the 320 x 172 landscape panel.
// Squircle eyes: 36x36 px, corner radius 8, gap 10 — matches RoboEyes defaults.
constexpr uint8_t kEyeWidth = 36;
constexpr uint8_t kEyeHeight = 36;
constexpr uint8_t kEyeRadius = 8;
constexpr int16_t kEyeSpacing = 10;
constexpr uint8_t kFaceEdgeMargin = 8;
constexpr int16_t kEyeCenterX = (kDisplayWidth - (2 * kEyeWidth + kEyeSpacing)) / 2;  // 119
constexpr int16_t kEyeCenterY = (kDisplayHeight - kEyeHeight) / 2;                    // 68

// RGB565 palette. RoboEyes draws with palette indices 0 (background) and
// 1 (eyes); EyesCanvas maps them to these colours.
constexpr uint16_t kColorBackground = 0x0000;  // pure black
constexpr uint16_t kColorEyes = 0xFFFF;        // pure white (255, 255, 255)

// ---------------------------------------------------------------------------
// Touch (AXS5106L)
// ---------------------------------------------------------------------------
constexpr uint32_t kTouchI2cHz = 100000;
constexpr uint32_t kTouchPollMs = 15;
constexpr uint8_t kTouchDebounceSamples = 2;
constexpr uint8_t kTouchFaultBudget = 5;          // consecutive I2C failures
constexpr uint32_t kTouchReinitBackoffMs = 250;
constexpr uint8_t kMaxTouchPoints = 5;

// ---------------------------------------------------------------------------
// Audio: INMP441 capture + MAX98357A playback
// ---------------------------------------------------------------------------
constexpr uint32_t kCaptureSampleRate = 16000;
constexpr uint8_t kMaxRecordSeconds = 15;
constexpr uint32_t kMaxRecordSamples = kCaptureSampleRate * kMaxRecordSeconds;
constexpr uint32_t kMinRecordMs = 600;
constexpr uint32_t kMinRecordSamples = kCaptureSampleRate * kMinRecordMs / 1000;
constexpr uint32_t kMicDiscardMs = 100;  // flush INMP441 after clock start
constexpr uint32_t kMicDiscardSamples = kCaptureSampleRate * kMicDiscardMs / 1000;
constexpr uint32_t kWavHeaderBytes = 44;
constexpr size_t kRecordBufferBytes = kWavHeaderBytes + kMaxRecordSamples * sizeof(int16_t);

// Multipart upload scratch (header + WAV + closing boundary). Worst case is
// under 481 KB; 496 KiB leaves headroom for provisioning-sized API keys.
constexpr size_t kUploadBufferBytes = 496u * 1024u;
constexpr uint32_t kMaxUploadBytes = 2000000;  // backend MAX_UPLOAD_BYTES

// Downloaded reply WAV (max ~40 s at 24 kHz mono 16-bit in 2 MiB).
constexpr size_t kPlaybackBufferBytes = 2u * 1024u * 1024u;
constexpr uint32_t kMinPlaybackSampleRate = 8000;
constexpr uint32_t kMaxPlaybackSampleRate = 48000;
constexpr uint32_t kToneSampleRate = 24000;
constexpr uint32_t kAudioTaskCore = 1;
constexpr uint8_t kAudioTaskPriority = 3;

constexpr uint8_t kMicGainShift = 15;    // raw 32-bit -> int16 with +6 dB
constexpr int32_t kPlaybackVolumeQ15 = 26214;  // 0.80 software volume ceiling
constexpr uint32_t kPlaybackRampMs = 10;
constexpr uint32_t kAudioIdleDrainMs = 80;  // let DMA ring finish after WAV end
constexpr uint32_t kAudioTaskStack = 8192;
constexpr uint32_t kAudioDmaDescs = 6;
constexpr uint32_t kAudioDmaFrames = 240;  // 15 ms (capture) / 10 ms (playback)
constexpr uint32_t kI2sReadTimeoutMs = 60;
constexpr uint32_t kI2sWriteTimeoutMs = 250;
constexpr uint32_t kAudioChunkMs = 20;
constexpr uint32_t kCaptureChunkSamples = kCaptureSampleRate * kAudioChunkMs / 1000;
constexpr uint32_t kPlaybackChunkFrames = 240;
constexpr uint32_t kAudioDrainTimeoutMs = 1500;
constexpr uint32_t kAudioEventQueueSendMs = 10;
constexpr uint32_t kPlaybackDefaultRate = 24000;
constexpr uint32_t kMaxConsecutiveReadTimeouts = 5;
constexpr uint32_t kAudioQueueDepth = 6;
constexpr uint32_t kAudioEventQueueDepth = 8;
constexpr uint32_t kAudioFadeOutMs = 5;
constexpr uint32_t kAudioMinWavBytes = 44 + 2;

// Built-in diagnostics on the serial console.
constexpr uint32_t kTestToneHz = 440;
constexpr uint32_t kTestToneMs = 400;
constexpr uint32_t kTestToneVolumeQ15 = 16384;  // 0.50
constexpr uint32_t kMicTestMs = 2000;

// ---------------------------------------------------------------------------
// Networking and backend contract
// ---------------------------------------------------------------------------
constexpr uint32_t kNetTaskStack = 16384;
constexpr uint32_t kNetQueueDepth = 4;
constexpr uint32_t kNetEventQueueDepth = 4;
constexpr uint32_t kHttpConnectTimeoutMs = 20000;
constexpr unsigned long kTlsHandshakeTimeoutSec = 20;
constexpr uint32_t kHttpSendTimeoutMs = 45000;
constexpr uint32_t kHttpVoiceResponseTimeoutMs = 125000;  // Fly cold start headroom
constexpr uint32_t kHttpVoiceTotalTimeoutMs = 165000;     // connect+TLS+write+response
constexpr uint32_t kHttpAudioResponseTimeoutMs = 45000;
constexpr uint32_t kHttpAudioTotalTimeoutMs = 90000;
constexpr uint32_t kHttpIoTimeoutMs = 5000;    // stalled read/write timeout after TLS
constexpr uint32_t kHttpPollDelayMs = 2;       // wait between empty socket polls
constexpr uint32_t kHttpLinkCheckMs = 100;     // how often to probe peer close while idle
constexpr size_t kHttpHeaderBufferBytes = 16384;
constexpr uint32_t kSntpServerCount = 3;
constexpr size_t kMaxJsonResponseBytes = 16384;
constexpr size_t kMaxHttpHeaderLineBytes = 1024;
constexpr size_t kMaxHttpHeaders = 64;
constexpr size_t kMaxHttpHeaderBytes = 16384;
constexpr uint32_t kWifiConnectTimeoutMs = 20000;
constexpr uint32_t kSntpWaitMs = 15000;
constexpr uint32_t kWifiRetryMinMs = 2000;
constexpr uint32_t kWifiRetryMaxMs = 30000;
constexpr uint32_t kWifiPollIdleMs = 500;
constexpr int64_t kMinValidEpoch = 1735689600;  // 2025-01-01T00:00:00Z
constexpr uint32_t kSntpRetryBackoffMs = 5000;
constexpr uint32_t kNetWifiMaintenanceMs = 500;
constexpr uint32_t kNetRssiRefreshMs = 2000;
constexpr uint8_t kNetTaskPriority = 1;
constexpr uint8_t kNetTaskCore = 0;
constexpr uint32_t kHttpWriteSliceBytes = 16384;

constexpr size_t kMaxUrlLen = 255;
constexpr size_t kMaxHostLen = 127;
constexpr size_t kMaxPathLen = 255;
constexpr size_t kMaxSsidLen = 32;
constexpr size_t kMaxWifiPassLen = 64;
constexpr size_t kMaxApiKeyLen = 128;
constexpr size_t kMaxBaseUrlLen = 192;
constexpr size_t kMaxAudioUrlLen = 256;
constexpr size_t kMaxMessageLen = 160;
constexpr size_t kMaxCodeLen = 40;
constexpr size_t kMaxStateLen = 24;
constexpr size_t kMaxRequestIdLen = 48;
constexpr size_t kMaxTextStore = 160;

constexpr uint8_t kMaxAutoRetries = 2;
constexpr uint32_t kDefaultRetryAfterSec = 5;
constexpr uint32_t kMinRetryAfterSec = 1;
constexpr uint32_t kMaxRetryAfterSec = 120;

// ---------------------------------------------------------------------------
// Controller timings and battery thresholds
// ---------------------------------------------------------------------------
constexpr uint32_t kControllerLoopMs = 5;
constexpr uint32_t kConfusedFaceHoldMs = 1100;  // 500 ms shake + settle hold
constexpr uint32_t kConfusedShakeMs = 500;
constexpr uint32_t kConfusedShakeStepMs = 80;
constexpr int16_t kConfusedShakeAmplitude = 7;
constexpr uint32_t kLaughFaceHoldMs = 1000;     // 500 ms bounce + settle hold
constexpr uint32_t kLaughBounceMs = 500;
constexpr uint32_t kLaughBounceStepMs = 110;
constexpr int16_t kLaughBounceAmplitude = 6;
constexpr uint32_t kBatteryPollMs = 2000;
constexpr uint8_t kBatterySampleCount = 8;
constexpr uint32_t kBatteryLowMv = 3400;
constexpr uint32_t kBatteryClearMv = 3550;
constexpr uint32_t kBatteryDividerScale = 3;  // (200K + 100K) / 100K
constexpr uint32_t kBatteryUnknownMinMv = 1500;  // below this: no battery/float
constexpr uint32_t kStatusLogEveryNSeconds = 0;  // 0 = only on request

}  // namespace cfg
