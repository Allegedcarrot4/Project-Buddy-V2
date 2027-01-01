// Host test for the wav_utils module.
// Compile: clang++ -std=c++17 -I../src -I. test_wav.cpp wav_utils.cpp -o test_wav
#include <cstdio>
#include <cstring>

#include "wav_utils.h"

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

void testWriteAndParseHeader() {
  TEST("writeHeader + parseHeader round-trip");
  uint8_t buf[1044];
  wav::writeHeader(buf, 1000, 16000, 1, 16);

  wav::WavInfo info;
  wav::ParseError err = wav::parseHeader(buf, 1044, info);
  ASSERT(err == wav::ParseError::None, "parse should succeed");
  ASSERT(info.formatTag == 1, "format tag should be PCM");
  ASSERT(info.channels == 1, "channels should be mono");
  ASSERT(info.sampleRate == 16000, "sample rate should be 16000");
  ASSERT(info.bitsPerSample == 16, "bits should be 16");
  ASSERT(info.blockAlign == 2, "block align should be 2");
  ASSERT(info.byteRate == 32000, "byte rate should be 32000");
  ASSERT(info.dataOffset == 44, "data offset should be 44");
  ASSERT(info.dataBytes == 1000, "data bytes should be 1000");
  ASSERT(info.frames == 500, "frames should be 500");
  PASS();
}

void testParseStereo() {
  TEST("parseHeader - stereo");
  uint8_t buf[1044];
  wav::writeHeader(buf, 2000, 24000, 2, 16);

  wav::WavInfo info;
  wav::ParseError err = wav::parseHeader(buf, 2044, info);
  ASSERT(err == wav::ParseError::None, "parse should succeed");
  ASSERT(info.channels == 2, "channels should be stereo");
  ASSERT(info.sampleRate == 24000, "sample rate should be 24000");
  ASSERT(info.blockAlign == 4, "block align should be 4");
  ASSERT(info.byteRate == 96000, "byte rate should be 96000");
  PASS();
}

void testParseErrors() {
  TEST("parseHeader - too short");
  uint8_t buf[10] = {0};
  wav::WavInfo info;
  wav::ParseError err = wav::parseHeader(buf, 10, info);
  ASSERT(err == wav::ParseError::TooShort, "should be TooShort");
  PASS();

  TEST("parseHeader - not RIFF");
  uint8_t buf2[20] = {0};
  memcpy(buf2, "NOPE", 4);
  err = wav::parseHeader(buf2, 20, info);
  ASSERT(err == wav::ParseError::NotRiff, "should be NotRiff");
  PASS();

  TEST("parseHeader - not WAVE");
  uint8_t buf3[20] = {0};
  memcpy(buf3, "RIFF", 4);
  memcpy(buf3 + 8, "NOVE", 4);
  err = wav::parseHeader(buf3, 20, info);
  ASSERT(err == wav::ParseError::NotWave, "should be NotWave");
  PASS();

  TEST("parseHeader - missing fmt");
  uint8_t buf4[60] = {0};
  memcpy(buf4, "RIFF", 4);
  memcpy(buf4 + 8, "WAVE", 4);
  memcpy(buf4 + 12, "data", 4);
  *(uint32_t*)(buf4 + 16) = 0;
  err = wav::parseHeader(buf4, 60, info);
  ASSERT(err == wav::ParseError::MissingFmt, "should be MissingFmt");
  PASS();

  TEST("parseHeader - unsupported format tag");
  uint8_t buf5[100] = {0};
  memcpy(buf5, "RIFF", 4);
  memcpy(buf5 + 8, "WAVE", 4);
  memcpy(buf5 + 12, "fmt ", 4);
  *(uint32_t*)(buf5 + 16) = 16;
  *(uint16_t*)(buf5 + 20) = 7;
  err = wav::parseHeader(buf5, 100, info);
  ASSERT(err == wav::ParseError::InvalidFormatTag, "should be InvalidFormatTag");
  PASS();
}

void testParseExtraChunks() {
  TEST("parseHeader - extra chunks before data");
  uint8_t buf[200] = {0};
  memcpy(buf, "RIFF", 4);
  *(uint32_t*)(buf + 4) = 100;
  memcpy(buf + 8, "WAVE", 4);

  memcpy(buf + 12, "JUNK", 4);
  *(uint32_t*)(buf + 16) = 8;
  memset(buf + 20, 0, 8);

  memcpy(buf + 28, "fmt ", 4);
  *(uint32_t*)(buf + 32) = 16;
  *(uint16_t*)(buf + 36) = 1;
  *(uint16_t*)(buf + 38) = 1;
  *(uint32_t*)(buf + 40) = 16000;
  *(uint32_t*)(buf + 44) = 32000;
  *(uint16_t*)(buf + 48) = 2;
  *(uint16_t*)(buf + 50) = 16;

  memcpy(buf + 52, "data", 4);
  *(uint32_t*)(buf + 56) = 4;
  *(uint16_t*)(buf + 60) = 1000;

  wav::WavInfo info;
  wav::ParseError err = wav::parseHeader(buf, 200, info);
  ASSERT(err == wav::ParseError::None, "parse should succeed with extra chunks");
  ASSERT(info.dataOffset == 60, "data offset should be 60");
  ASSERT(info.dataBytes == 4, "data bytes should be 4");
  PASS();
}

void testErrorString() {
  TEST("errorString");
  ASSERT(strcmp(wav::errorString(wav::ParseError::None), "ok") == 0, "None");
  ASSERT(strcmp(wav::errorString(wav::ParseError::NotRiff), "missing RIFF header") == 0, "NotRiff");
  ASSERT(strcmp(wav::errorString(wav::ParseError::InvalidSampleRate), "unsupported sample rate") == 0, "InvalidSampleRate");
  PASS();
}

int main() {
  testWriteAndParseHeader();
  testParseStereo();
  testParseErrors();
  testParseExtraChunks();
  testErrorString();

  printf("\n%d/%d tests passed\n", gPassed, gTests);
  return gPassed == gTests ? 0 : 1;
}
