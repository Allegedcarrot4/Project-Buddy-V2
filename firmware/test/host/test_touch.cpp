// Host test for the touch_math module.
// Compile: clang++ -std=c++17 -I../src -I. test_touch.cpp touch_math.cpp -o test_touch
#include <cstdio>
#include <cstring>

#include "touch_math.h"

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

void testDecodePacket() {
  TEST("decodePacket - two points");
  // [0]=gesture, [1]=count=2, then 2 points * 6 bytes
  // x = ((p[0] & 0x0F) << 8) | p[1], y = ((p[2] & 0x0F) << 8) | p[3]
  // Bytes 6-7 are unused gap between points
  uint8_t data[14] = {0x00, 0x02,
                      // Point 0: x=0x123, y=0x456
                      0x01, 0x23, 0x04, 0x56,
                      0x00, 0x00,  // gap
                      // Point 1: x=0x789, y=0xABC
                      0x07, 0x89, 0x0A, 0xBC};
  touch::RawPoint out[2] = {};
  uint8_t count = touch::decodePacket(data, sizeof(data), out, 2);
  ASSERT(count == 2, "should decode 2 points");
  ASSERT(out[0].x == 0x123, "point 0 x should be 0x123");
  ASSERT(out[0].y == 0x456, "point 0 y should be 0x456");
  ASSERT(out[1].x == 0x789, "point 1 x should be 0x789");
  ASSERT(out[1].y == 0xABC, "point 1 y should be 0xABC");
  PASS();

  TEST("decodePacket - one point");
  uint8_t data2[8] = {0x00, 0x01, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03};
  touch::RawPoint out2[2] = {};
  count = touch::decodePacket(data2, sizeof(data2), out2, 2);
  ASSERT(count == 1, "should decode 1 point");
  ASSERT(out2[0].x == 1, "point 0 x should be 1");
  ASSERT(out2[0].y == 2, "point 0 y should be 2");
  PASS();

  TEST("decodePacket - null data");
  count = touch::decodePacket(nullptr, 0, nullptr, 0);
  ASSERT(count == 0, "null data should return 0");
  PASS();

  TEST("decodePacket - maxOut limit");
  uint8_t data3[14] = {0x00, 0x05, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03,
                       0x00, 0x04, 0x00, 0x05, 0x00, 0x06};
  touch::RawPoint out3[1] = {};
  count = touch::decodePacket(data3, sizeof(data3), out3, 1);
  ASSERT(count == 1, "should be limited to maxOut=1");
  PASS();
}

void testMapPoint() {
  TEST("mapPoint - rotation 0");
  touch::Point p = touch::mapPoint(100, 200, 172, 320, 0);
  ASSERT(p.valid, "point should be valid");
  ASSERT(p.x == 171 - 100, "rotation 0: x = width-1-rawX");
  ASSERT(p.y == 200, "rotation 0: y = rawY");
  PASS();

  TEST("mapPoint - rotation 0 out of bounds");
  p = touch::mapPoint(500, 200, 172, 320, 0);
  ASSERT(!p.valid, "out of bounds should be invalid");
  PASS();

  TEST("mapPoint - rotation 1");
  // Rotation 1 swaps x and y, so rawX=100 -> y=100 (fits in 320 height),
  // rawY=50 -> x=50 (fits in 172 width)
  p = touch::mapPoint(100, 50, 172, 320, 1);
  ASSERT(p.valid, "point should be valid");
  ASSERT(p.x == 50, "rotation 1: x = rawY");
  ASSERT(p.y == 100, "rotation 1: y = rawX");
  PASS();

  TEST("mapPoint - rotation 2");
  p = touch::mapPoint(100, 200, 172, 320, 2);
  ASSERT(p.valid, "point should be valid");
  ASSERT(p.x == 100, "rotation 2: x = rawX");
  ASSERT(p.y == 320 - 1 - 200, "rotation 2: y = height-1-rawY");
  PASS();

  TEST("mapPoint - rotation 3");
  // Rotation 3: x = width-1-rawY, y = height-1-rawX
  // Use rawY=50 -> x=121 (fits in 172 width), rawX=100 -> y=219 (fits in 320 height)
  p = touch::mapPoint(100, 50, 172, 320, 3);
  ASSERT(p.valid, "point should be valid");
  ASSERT(p.x == 172 - 1 - 50, "rotation 3: x = width-1-rawY");
  ASSERT(p.y == 320 - 1 - 100, "rotation 3: y = height-1-rawX");
  PASS();

  TEST("mapPoint - invalid dimensions");
  p = touch::mapPoint(10, 10, 0, 320, 0);
  ASSERT(!p.valid, "zero width should be invalid");
  p = touch::mapPoint(10, 10, 172, 0, 0);
  ASSERT(!p.valid, "zero height should be invalid");
  PASS();
}

int main() {
  testDecodePacket();
  testMapPoint();

  printf("\n%d/%d tests passed\n", gPassed, gTests);
  return gPassed == gTests ? 0 : 1;
}
