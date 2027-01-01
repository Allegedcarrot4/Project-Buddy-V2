// Pure AXS5106L packet decoding and coordinate mapping (host-testable).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace touch {

struct RawPoint {
  uint16_t x;
  uint16_t y;
};

struct Point {
  uint16_t x;
  uint16_t y;
  bool valid;
};

// Decodes up to maxOut touch points from an AXS5106L register 0x01 packet.
// Layout: [0] ignored, [1] touch count, then 6 bytes per point:
//   x = ((p[0] & 0x0F) << 8) | p[1]
//   y = ((p[2] & 0x0F) << 8) | p[3]
// Points that do not fit in `len` are ignored, so a 14-byte read safely
// yields at most two points even when the controller reports more.
uint8_t decodePacket(const uint8_t* data, size_t len, RawPoint* out,
                     uint8_t maxOut);

// Maps raw panel coordinates to display coordinates for rotation 0..3.
// Rotation 0 matches Waveshare's driver: x = width - 1 - rawX, y = rawY.
// `valid` is false when the mapped point falls outside the display bounds.
Point mapPoint(uint16_t rawX, uint16_t rawY, int16_t width, int16_t height,
               uint8_t rotation);

}  // namespace touch
