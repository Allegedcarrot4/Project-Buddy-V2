// Host test for the protocol module.
// Compile: clang++ -std=c++17 -I../src -I. -I../.pio/libdeps/waveshare_esp32_s3_touch_lcd_147/ArduinoJson/src test_protocol.cpp protocol.cpp validation.cpp -o test_protocol
#include <cstdio>
#include <cstring>

#include "protocol.h"

static int gTests = 0;
static int gPassed = 0;

#define TEST(name)                                                            \
  printf("TEST: %s ... ", name);                                              \
  ++gTests
#define PASS()                                                                \
  do {                                                                        \
    printf("PASS\n");                                                         \
    ++gPassed;                                                                \
  } while (0)
#define FAIL(msg)                                                             \
  do {                                                                        \
    printf("FAIL: %s\n", msg);                                                \
  } while (0)
#define ASSERT(cond, msg)                                                     \
  do {                                                                        \
    if (!(cond)) {                                                            \
      FAIL(msg);                                                              \
      return;                                                                 \
    }                                                                         \
  } while (0)

void testSuccess() {
  TEST("evaluateTurnResponse - success");
  validation::ParsedUrl base;
  validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", base, false);
  const char* body = R"({"state":"success","code":"ok","text":"Hello","audio_url":"https://project-buddy-v2.fly.dev/v1/audio/abc_tts.wav","sample_rate":24000,"duration_s":3.5,"request_id":"req1"})";
  auto res = protocol::evaluateTurnResponse(200, body, strlen(body), base, "req1");
  ASSERT(res.outcome == protocol::TurnOutcome::Success, "should be Success");
  ASSERT(res.httpStatus == 200, "http status should be 200");
  ASSERT(strcmp(res.state, "success") == 0, "state should be success");
  ASSERT(strcmp(res.text, "Hello") == 0, "text should match");
  ASSERT(strcmp(res.audioUrl, "https://project-buddy-v2.fly.dev/v1/audio/abc_tts.wav") == 0, "audio URL should match");
  ASSERT(res.sampleRate == 24000, "sample rate should be 24000");
  PASS();
}

void testAuthRequired() {
  TEST("evaluateTurnResponse - 401 auth");
  validation::ParsedUrl base;
  validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", base, false);
  const char* body = R"({"state":"error","code":"auth_required","message":"invalid key"})";
  auto res = protocol::evaluateTurnResponse(401, body, strlen(body), base, nullptr);
  ASSERT(res.outcome == protocol::TurnOutcome::AuthRequired, "should be AuthRequired");
  ASSERT(strcmp(res.code, "auth_required") == 0, "code should be auth_required");
  PASS();
}

void testRetry() {
  TEST("evaluateTurnResponse - retry");
  validation::ParsedUrl base;
  validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", base, false);
  const char* body = R"({"state":"retry","code":"cold_start_timeout","retry_after":10})";
  auto res = protocol::evaluateTurnResponse(200, body, strlen(body), base, nullptr);
  ASSERT(res.outcome == protocol::TurnOutcome::Retry, "should be Retry");
  ASSERT(res.retryAfterSec == 10, "retry after should be 10");
  PASS();
}

void testQuotaReached() {
  TEST("evaluateTurnResponse - quota reached");
  validation::ParsedUrl base;
  validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", base, false);
  const char* body = R"({"state":"quota_reached","code":"gpu_quota_exceeded"})";
  auto res = protocol::evaluateTurnResponse(200, body, strlen(body), base, nullptr);
  ASSERT(res.outcome == protocol::TurnOutcome::QuotaReached, "should be QuotaReached");
  PASS();
}

void testUnavailable() {
  TEST("evaluateTurnResponse - unavailable");
  validation::ParsedUrl base;
  validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", base, false);
  const char* body = R"({"state":"unavailable"})";
  auto res = protocol::evaluateTurnResponse(503, body, strlen(body), base, nullptr);
  ASSERT(res.outcome == protocol::TurnOutcome::Unavailable, "should be Unavailable");
  PASS();
}

void testTtsFailed() {
  TEST("evaluateTurnResponse - tts_failed");
  validation::ParsedUrl base;
  validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", base, false);
  const char* body = R"({"state":"error","code":"tts_failed","text":"TTS service error"})";
  auto res = protocol::evaluateTurnResponse(200, body, strlen(body), base, nullptr);
  ASSERT(res.outcome == protocol::TurnOutcome::Error, "should be Error");
  ASSERT(strcmp(res.code, "tts_failed") == 0, "code should be tts_failed");
  ASSERT(strcmp(res.text, "TTS service error") == 0, "text should match");
  PASS();
}

void testInvalidAudioUrl() {
  TEST("evaluateTurnResponse - success with invalid audio URL");
  validation::ParsedUrl base;
  validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", base, false);
  const char* body = R"({"state":"success","code":"ok","text":"Hello","audio_url":"https://evil.com/v1/audio/abc.wav"})";
  auto res = protocol::evaluateTurnResponse(200, body, strlen(body), base, nullptr);
  ASSERT(res.outcome == protocol::TurnOutcome::Error, "should be Error (invalid audio URL)");
  PASS();
}

void testHttpFallback() {
  TEST("evaluateTurnResponse - HTTP 500 non-JSON");
  validation::ParsedUrl base;
  validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", base, false);
  auto res = protocol::evaluateTurnResponse(500, nullptr, 0, base, nullptr);
  ASSERT(res.outcome == protocol::TurnOutcome::Unavailable, "should be Unavailable");
  PASS();
}

void testEvaluateErrorResponse() {
  TEST("evaluateErrorResponse - 401");
  auto res = protocol::evaluateErrorResponse(401, nullptr, 0, nullptr);
  ASSERT(res.outcome == protocol::TurnOutcome::AuthRequired, "should be AuthRequired");
  PASS();

  TEST("evaluateErrorResponse - 503");
  auto res2 = protocol::evaluateErrorResponse(503, nullptr, 0, nullptr);
  ASSERT(res2.outcome == protocol::TurnOutcome::Unavailable, "should be Unavailable");
  PASS();
}

void testOutcomeName() {
  TEST("outcomeName");
  ASSERT(strcmp(protocol::outcomeName(protocol::TurnOutcome::Success), "success") == 0, "success");
  ASSERT(strcmp(protocol::outcomeName(protocol::TurnOutcome::Retry), "retry") == 0, "retry");
  ASSERT(strcmp(protocol::outcomeName(protocol::TurnOutcome::QuotaReached), "quota_reached") == 0, "quota_reached");
  ASSERT(strcmp(protocol::outcomeName(protocol::TurnOutcome::AuthRequired), "auth_required") == 0, "auth_required");
  ASSERT(strcmp(protocol::outcomeName(protocol::TurnOutcome::Unavailable), "unavailable") == 0, "unavailable");
  ASSERT(strcmp(protocol::outcomeName(protocol::TurnOutcome::Error), "error") == 0, "error");
  PASS();
}

int main() {
  testSuccess();
  testAuthRequired();
  testRetry();
  testQuotaReached();
  testUnavailable();
  testTtsFailed();
  testInvalidAudioUrl();
  testHttpFallback();
  testEvaluateErrorResponse();
  testOutcomeName();

  printf("\n%d/%d tests passed\n", gPassed, gTests);
  return gPassed == gTests ? 0 : 1;
}
