#include "protocol.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

namespace protocol {
namespace {

bool equals(const char* a, const char* b) {
  return a != nullptr && b != nullptr && strcmp(a, b) == 0;
}

bool isRetryCode(const char* code) {
  return equals(code, "gpu_unavailable") || equals(code, "cold_start_timeout") ||
         equals(code, "rate_limited");
}

void copySanitized(char* dst, size_t cap, const char* src) {
  if (cap == 0) {
    return;
  }
  size_t i = 0;
  if (src != nullptr) {
    for (; src[i] != '\0' && i + 1 < cap; ++i) {
      const unsigned char c = static_cast<unsigned char>(src[i]);
      if (c < 0x20 || c == 0x7F) {
        dst[i] = ' ';
      } else {
        dst[i] = static_cast<char>(c);
      }
    }
  }
  dst[i] = '\0';
}

void copyToken(char* dst, size_t cap, const char* src) {
  if (cap == 0) {
    return;
  }
  size_t i = 0;
  if (src != nullptr) {
    for (; src[i] != '\0' && i + 1 < cap; ++i) {
      const unsigned char c = static_cast<unsigned char>(src[i]);
      dst[i] = (c >= 0x21 && c <= 0x7E) ? static_cast<char>(c) : '_';
    }
  }
  dst[i] = '\0';
}

void setCodeAndMessage(TurnResult& out, const char* code, const char* message) {
  copyToken(out.code, sizeof(out.code), code);
  copySanitized(out.message, sizeof(out.message), message);
}

void setHttpFallback(TurnResult& out, int status) {
  char code[24];
  char message[80];
  if (status == 401) {
    out.outcome = TurnOutcome::AuthRequired;
    setCodeAndMessage(out, "auth_required",
                      "authentication failed (non-JSON response)");
  } else if (status == 429) {
    out.outcome = TurnOutcome::Retry;
    out.retryAfterSec = cfg::kDefaultRetryAfterSec;
    setCodeAndMessage(out, "rate_limited", "HTTP 429 (non-JSON response)");
  } else if (status >= 500) {
    out.outcome = TurnOutcome::Unavailable;
    snprintf(code, sizeof(code), "http_%d", status);
    snprintf(message, sizeof(message), "service unavailable (HTTP %d)", status);
    setCodeAndMessage(out, code, message);
  } else {
    out.outcome = TurnOutcome::Error;
    snprintf(code, sizeof(code), "http_%d", status);
    snprintf(message, sizeof(message), "unexpected HTTP %d response", status);
    setCodeAndMessage(out, code, message);
  }
}

const char* stringField(JsonDocument& doc, const char* key) {
  JsonVariant v = doc[key];
  if (v.is<const char*>()) {
    return v.as<const char*>();
  }
  return nullptr;
}

uint32_t retryAfterField(JsonDocument& doc) {
  JsonVariant v = doc["retry_after"];
  long value = -1;
  if (v.is<long>()) {
    value = v.as<long>();
  } else if (v.is<double>()) {
    const double d = v.as<double>();
    if (d > 0.0 && d < 1000000.0) {
      value = static_cast<long>(d);
    }
  }
  if (value <= 0) {
    return cfg::kDefaultRetryAfterSec;
  }
  uint32_t sec = static_cast<uint32_t>(value);
  if (sec < cfg::kMinRetryAfterSec) {
    sec = cfg::kMinRetryAfterSec;
  }
  if (sec > cfg::kMaxRetryAfterSec) {
    sec = cfg::kMaxRetryAfterSec;
  }
  return sec;
}

TurnResult evaluate(int httpStatus, const char* body, size_t bodyLen,
                    const validation::ParsedUrl* baseOrigin, bool allowSuccess,
                    const char* headerRequestId) {
  TurnResult out;
  out.httpStatus = httpStatus;
  out.outcome = TurnOutcome::Error;

  const bool bodyUsable = body != nullptr && bodyLen > 0;
  JsonDocument doc;
  bool jsonOk = false;
  if (bodyUsable) {
    const DeserializationError err = deserializeJson(doc, body, bodyLen);
    jsonOk = !err && doc.is<JsonObject>();
  }

  if (!jsonOk) {
    setHttpFallback(out, httpStatus);
    if (headerRequestId != nullptr) {
      copyToken(out.requestId, sizeof(out.requestId), headerRequestId);
    }
    return out;
  }

  const char* state = stringField(doc, "state");
  const char* code = stringField(doc, "code");
  const char* message = stringField(doc, "message");
  const char* requestId = stringField(doc, "request_id");
  copyToken(out.state, sizeof(out.state), state);
  copyToken(out.code, sizeof(out.code), code);
  copySanitized(out.message, sizeof(out.message), message);
  copyToken(out.requestId, sizeof(out.requestId),
            (requestId != nullptr && requestId[0] != '\0') ? requestId
                                                           : headerRequestId);

  if (httpStatus == 401 || equals(code, "auth_required")) {
    out.outcome = TurnOutcome::AuthRequired;
    if (out.code[0] == '\0') {
      copyToken(out.code, sizeof(out.code), "auth_required");
    }
    if (out.message[0] == '\0') {
      copySanitized(out.message, sizeof(out.message),
                    "authentication failed (HTTP 401)");
    }
    return out;
  }

  if (equals(state, "quota_reached") || equals(code, "gpu_quota_exceeded")) {
    out.outcome = TurnOutcome::QuotaReached;
    return out;
  }

  if (equals(state, "retry") || isRetryCode(code)) {
    out.outcome = TurnOutcome::Retry;
    out.retryAfterSec = retryAfterField(doc);
    return out;
  }

  if (equals(state, "unavailable")) {
    out.outcome = TurnOutcome::Unavailable;
    return out;
  }

  if (equals(state, "success") && equals(code, "ok") && httpStatus == 200) {
    const char* text = stringField(doc, "text");
    const char* audioUrl = stringField(doc, "audio_url");
    if (!allowSuccess) {
      out.outcome = TurnOutcome::Error;
      setCodeAndMessage(out, "bad_response",
                        "unexpected success body from audio endpoint");
      return out;
    }
    if (text == nullptr || text[0] == '\0') {
      out.outcome = TurnOutcome::Error;
      setCodeAndMessage(out, "bad_response", "success response is missing text");
      return out;
    }
    validation::ParsedUrl parsedAudio;
    const char* urlErr = validation::validateAudioUrl(audioUrl, *baseOrigin,
                                                      parsedAudio);
    if (urlErr != nullptr) {
      out.outcome = TurnOutcome::Error;
      setCodeAndMessage(out, "bad_response", urlErr);
      return out;
    }
    out.outcome = TurnOutcome::Success;
    copySanitized(out.text, sizeof(out.text), text);
    copyToken(out.audioUrl, sizeof(out.audioUrl), audioUrl);
    JsonVariant sr = doc["sample_rate"];
    if (sr.is<long>()) {
      const long v = sr.as<long>();
      if (v >= static_cast<long>(cfg::kMinPlaybackSampleRate) &&
          v <= static_cast<long>(cfg::kMaxPlaybackSampleRate)) {
        out.sampleRate = static_cast<uint32_t>(v);
      }
    }
    JsonVariant dur = doc["duration_s"];
    if (dur.is<double>()) {
      const double d = dur.as<double>();
      if (d >= 0.0 && d < 3600.0) {
        out.durationS = static_cast<float>(d);
      }
    }
    return out;
  }

  if (equals(state, "error")) {
    out.outcome = TurnOutcome::Error;
    if (out.code[0] == '\0') {
      copyToken(out.code, sizeof(out.code), "error");
    }
    const char* text = stringField(doc, "text");
    if (equals(code, "tts_failed") && text != nullptr) {
      copySanitized(out.text, sizeof(out.text), text);
    }
    return out;
  }

  // Unrecognised/absent state: fall back to the HTTP status class.
  if (httpStatus == 429) {
    out.outcome = TurnOutcome::Retry;
    out.retryAfterSec = retryAfterField(doc);
    if (out.code[0] == '\0') {
      copyToken(out.code, sizeof(out.code), "rate_limited");
    }
    return out;
  }
  if (httpStatus >= 500) {
    out.outcome = TurnOutcome::Unavailable;
    if (out.code[0] == '\0') {
      char buf[24];
      snprintf(buf, sizeof(buf), "http_%d", httpStatus);
      copyToken(out.code, sizeof(out.code), buf);
    }
    if (out.message[0] == '\0') {
      snprintf(out.message, sizeof(out.message),
               "service unavailable (HTTP %d)", httpStatus);
    }
    return out;
  }
  out.outcome = TurnOutcome::Error;
  if (out.code[0] == '\0') {
    copyToken(out.code, sizeof(out.code), "bad_response");
  }
  if (out.message[0] == '\0') {
    copySanitized(out.message, sizeof(out.message),
                  "invalid response from backend");
  }
  return out;
}

}  // namespace

const char* outcomeName(TurnOutcome outcome) {
  switch (outcome) {
    case TurnOutcome::None:
      return "none";
    case TurnOutcome::Success:
      return "success";
    case TurnOutcome::Retry:
      return "retry";
    case TurnOutcome::QuotaReached:
      return "quota_reached";
    case TurnOutcome::AuthRequired:
      return "auth_required";
    case TurnOutcome::Unavailable:
      return "unavailable";
    case TurnOutcome::Error:
      return "error";
  }
  return "unknown";
}

TurnResult evaluateTurnResponse(int httpStatus, const char* body, size_t bodyLen,
                                const validation::ParsedUrl& baseOrigin,
                                const char* headerRequestId) {
  return evaluate(httpStatus, body, bodyLen, &baseOrigin, true, headerRequestId);
}

TurnResult evaluateErrorResponse(int httpStatus, const char* body,
                                 size_t bodyLen, const char* headerRequestId) {
  return evaluate(httpStatus, body, bodyLen, nullptr, false, headerRequestId);
}

}  // namespace protocol
