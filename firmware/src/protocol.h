// Backend contract mapping: HTTP status + JSON body -> firmware outcome.
// Uses ArduinoJson; compiled by the firmware and host tests.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "validation.h"

namespace protocol {

enum class TurnOutcome : uint8_t {
  None = 0,
  Success,        // audio_url validated, reply audio follows
  Retry,          // transient; auto-retry after retryAfterSec (max 2)
  QuotaReached,   // stop retrying until the user intervenes
  AuthRequired,   // API key rejected; stays until key reconfigured
  Unavailable,    // service temporarily down; sleep until tap
  Error,          // structured processing failure (e.g. no_speech)
};

struct TurnResult {
  TurnOutcome outcome = TurnOutcome::None;
  int httpStatus = 0;
  uint32_t retryAfterSec = 0;
  uint32_t sampleRate = 0;
  float durationS = 0.0f;
  char state[cfg::kMaxStateLen + 1] = {};
  char code[cfg::kMaxCodeLen + 1] = {};
  char message[cfg::kMaxMessageLen + 1] = {};
  char text[cfg::kMaxTextStore + 1] = {};
  char requestId[cfg::kMaxRequestIdLen + 1] = {};
  char audioUrl[cfg::kMaxAudioUrlLen] = {};
};

const char* outcomeName(TurnOutcome outcome);

// Evaluates POST /v1/ai-voice-turn responses. `baseOrigin` is the parsed
// configured base URL; any audio_url must match its origin.
TurnResult evaluateTurnResponse(int httpStatus, const char* body, size_t bodyLen,
                                const validation::ParsedUrl& baseOrigin,
                                const char* headerRequestId = nullptr);

// Evaluates error responses from GET audio_url (success states are rejected).
TurnResult evaluateErrorResponse(int httpStatus, const char* body,
                                 size_t bodyLen,
                                 const char* headerRequestId = nullptr);

}  // namespace protocol
