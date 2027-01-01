// Host test for audio conversion helpers.
// Compile: clang++ -std=c++17 -I../src -I. test_audio.cpp audio_convert.cpp -o test_audio
#include <cstdio>
#include <cstdint>
#include <cstring>

#include "audio_convert.h"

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

void testMicSampleToInt16() {
  TEST("micSampleToInt16 - basic shift");
  // raw=0x00007FFF (32767), shift=0 -> 32767
  ASSERT(audio::micSampleToInt16(32767, 0) == 32767, "max int16");
  // raw=-32768, shift=0 -> -32768
  ASSERT(audio::micSampleToInt16(-32768, 0) == -32768, "min int16");
  // raw=65535, shift=1 -> 32767 (saturated: 65535 >> 1 = 32767)
  ASSERT(audio::micSampleToInt16(65535, 1) == 32767, "saturate high");
  // raw=-65536, shift=1 -> -32768 (saturated: -65536 >> 1 = -32768)
  ASSERT(audio::micSampleToInt16(-65536, 1) == -32768, "saturate low");
  // raw=16383, shift=1 -> 8191
  ASSERT(audio::micSampleToInt16(16383, 1) == 8191, "basic shift");
  // raw=32767, shift=15 -> 0 (32767 >> 15 = 0)
  ASSERT(audio::micSampleToInt16(32767, 15) == 0, "shift 15");
  // raw=65535, shift=15 -> 1 (65535 >> 15 = 1)
  ASSERT(audio::micSampleToInt16(65535, 15) == 1, "shift 15 big");
  PASS();
}

void testConvertMicBlock() {
  TEST("convertMicBlock - basic");
  int32_t in[3] = {0x00003FFF, -16384, 0x00007FFF};
  int16_t out[3] = {};
  size_t n = audio::convertMicBlock(in, out, 3, 1);
  ASSERT(n == 3, "should convert 3 samples");
  ASSERT(out[0] == 8191, "sample 0 (16383 >> 1 = 8191)");
  ASSERT(out[1] == -8192, "sample 1 (-16384 >> 1 = -8192)");
  PASS();
}

void testDuplicateMonoToStereo() {
  TEST("duplicateMonoToStereo");
  int16_t src[3] = {100, 200, 300};
  int16_t dst[6] = {};
  audio::duplicateMonoToStereo(src, dst, 3);
  ASSERT(dst[0] == 100 && dst[1] == 100, "frame 0");
  ASSERT(dst[2] == 200 && dst[3] == 200, "frame 1");
  ASSERT(dst[4] == 300 && dst[5] == 300, "frame 2");
  PASS();
}

void testApplyVolumeQ15() {
  TEST("applyVolumeQ15 - full volume");
  ASSERT(audio::applyVolumeQ15(1000, 32767) == 1000, "full volume");
  // half volume: 1000 * 16384 / 32768 = 500
  int16_t r = audio::applyVolumeQ15(1000, 16384);
  ASSERT(r == 500, "half volume");
  // zero volume
  r = audio::applyVolumeQ15(1000, 0);
  ASSERT(r == 0, "zero volume");
  // saturation (should return max int16)
  r = audio::applyVolumeQ15(32767, 32767);
  ASSERT(r >= 32767, "saturation at max");
  PASS();
}

int main() {
  testMicSampleToInt16();
  testConvertMicBlock();
  testDuplicateMonoToStereo();
  testApplyVolumeQ15();

  printf("\n%d/%d tests passed\n", gPassed, gTests);
  return gPassed == gTests ? 0 : 1;
}
