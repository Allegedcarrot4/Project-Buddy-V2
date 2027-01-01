// Host test for the validation module.
// Compile: clang++ -std=c++17 -I../src -I. test_validation.cpp validation.cpp -o test_validation
#include <cstdio>
#include <cstring>

#include "validation.h"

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

void testValidateApiKey() {
  TEST("validateApiKey");
  ASSERT(validation::validateApiKey(nullptr) != nullptr, "null should fail");
  ASSERT(validation::validateApiKey("") != nullptr, "empty should fail");
  ASSERT(validation::validateApiKey("abc123") == nullptr, "valid key should pass");
  ASSERT(validation::validateApiKey("key with space") != nullptr, "space should fail");
  PASS();
}

void testValidateSsid() {
  TEST("validateSsid");
  ASSERT(validation::validateSsid(nullptr) != nullptr, "null should fail");
  ASSERT(validation::validateSsid("") != nullptr, "empty should fail");
  ASSERT(validation::validateSsid("MyNetwork") == nullptr, "valid SSID should pass");
  PASS();
}

void testValidateWifiPassword() {
  TEST("validateWifiPassword");
  ASSERT(validation::validateWifiPassword(nullptr) != nullptr, "null should fail");
  ASSERT(validation::validateWifiPassword("") == nullptr, "empty (open network) should pass");
  ASSERT(validation::validateWifiPassword("12345678") == nullptr, "8-char pass should pass");
  ASSERT(validation::validateWifiPassword("1234567") != nullptr, "7-char pass should fail");
  ASSERT(validation::validateWifiPassword("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef") == nullptr, "64 hex should pass");
  PASS();
}

void testParseHttpsUrl() {
  TEST("parseHttpsUrl - valid base URL");
  validation::ParsedUrl url;
  const char* err = validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", url, false);
  ASSERT(err == nullptr, "valid base URL should parse");
  ASSERT(strcmp(url.host, "project-buddy-v2.fly.dev") == 0, "host should match");
  ASSERT(url.port == 443, "port should be 443");
  ASSERT(url.path[0] == '\0', "path should be empty");
  PASS();

  TEST("parseHttpsUrl - with explicit port");
  err = validation::parseHttpsUrl("https://example.com:8443", url, false);
  ASSERT(err == nullptr, "URL with port should parse");
  ASSERT(url.port == 8443, "port should be 8443");
  PASS();

  TEST("parseHttpsUrl - http rejected");
  err = validation::parseHttpsUrl("http://example.com", url, false);
  ASSERT(err != nullptr, "http:// should be rejected");
  PASS();

  TEST("parseHttpsUrl - no host");
  err = validation::parseHttpsUrl("https://", url, false);
  ASSERT(err != nullptr, "empty host should fail");
  PASS();

  TEST("parseHttpsUrl - IPv6 rejected");
  err = validation::parseHttpsUrl("https://[::1]", url, false);
  ASSERT(err != nullptr, "IPv6 should be rejected");
  PASS();

  TEST("parseHttpsUrl - query rejected");
  err = validation::parseHttpsUrl("https://example.com?x=1", url, false);
  ASSERT(err != nullptr, "query string should be rejected");
  PASS();
}

void testValidateAudioUrl() {
  TEST("validateAudioUrl - valid");
  validation::ParsedUrl base;
  validation::parseHttpsUrl("https://project-buddy-v2.fly.dev", base, false);
  validation::ParsedUrl audio;
  const char* err = validation::validateAudioUrl(
      "https://project-buddy-v2.fly.dev/v1/audio/abc123_tts.wav", base, audio);
  ASSERT(err == nullptr, "valid audio URL should pass");
  PASS();

  TEST("validateAudioUrl - wrong host");
  err = validation::validateAudioUrl(
      "https://evil.com/v1/audio/abc.wav", base, audio);
  ASSERT(err != nullptr, "wrong host should fail");
  PASS();

  TEST("validateAudioUrl - wrong path");
  err = validation::validateAudioUrl(
      "https://project-buddy-v2.fly.dev/v1/other/x.wav", base, audio);
  ASSERT(err != nullptr, "wrong path should fail");
  PASS();

  TEST("validateAudioUrl - http rejected");
  err = validation::validateAudioUrl(
      "http://project-buddy-v2.fly.dev/v1/audio/abc.wav", base, audio);
  ASSERT(err != nullptr, "http audio URL should fail");
  PASS();
}

void testHostEquals() {
  TEST("hostEquals");
  ASSERT(validation::hostEquals("Example.COM", "example.com"), "case-insensitive match");
  ASSERT(!validation::hostEquals("example.com", "evil.com"), "different hosts");
  ASSERT(!validation::hostEquals(nullptr, "example.com"), "null should fail");
  ASSERT(!validation::hostEquals("example.com", nullptr), "null should fail");
  PASS();
}

int main() {
  testValidateApiKey();
  testValidateSsid();
  testValidateWifiPassword();
  testParseHttpsUrl();
  testValidateAudioUrl();
  testHostEquals();

  printf("\n%d/%d tests passed\n", gPassed, gTests);
  return gPassed == gTests ? 0 : 1;
}
