#include "touch_math.h"

namespace touch {

uint8_t decodePacket(const uint8_t* data, size_t len, RawPoint* out,
                     uint8_t maxOut) {
  if (data == nullptr || out == nullptr || len < 2 || maxOut == 0) {
    return 0;
  }
  const uint8_t reported = data[1];
  const size_t fit = (len - 2) / 6;
  size_t count = reported;
  if (count > fit) {
    count = fit;
  }
  if (count > maxOut) {
    count = maxOut;
  }
  for (size_t i = 0; i < count; ++i) {
    const size_t off = 2 + i * 6;
    out[i].x = static_cast<uint16_t>(
        (static_cast<uint16_t>(data[off] & 0x0F) << 8) | data[off + 1]);
    out[i].y = static_cast<uint16_t>(
        (static_cast<uint16_t>(data[off + 2] & 0x0F) << 8) | data[off + 3]);
  }
  return static_cast<uint8_t>(count);
}

Point mapPoint(uint16_t rawX, uint16_t rawY, int16_t width, int16_t height,
               uint8_t rotation) {
  Point out = {0, 0, false};
  if (width <= 0 || height <= 0) {
    return out;
  }
  const int32_t w = width;
  const int32_t h = height;
  int32_t x = 0;
  int32_t y = 0;
  switch (rotation & 0x03u) {
    case 0:
      // Landscape orientation: panel rawX (0..171) -> display y (inverted),
      // panel rawY (0..319) -> display x.
      x = static_cast<int32_t>(rawY);
      y = h - 1 - static_cast<int32_t>(rawX);
      break;
    case 1:
      x = static_cast<int32_t>(rawY);
      y = static_cast<int32_t>(rawX);
      break;
    case 2:
      x = static_cast<int32_t>(rawX);
      y = h - 1 - static_cast<int32_t>(rawY);
      break;
    default:  // rotation 3
      x = w - 1 - static_cast<int32_t>(rawY);
      y = h - 1 - static_cast<int32_t>(rawX);
      break;
  }
  if (x < 0 || y < 0 || x >= w || y >= h) {
    return out;
  }
  out.x = static_cast<uint16_t>(x);
  out.y = static_cast<uint16_t>(y);
  out.valid = true;
  return out;
}

}  // namespace touch
