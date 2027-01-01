#include "face_canvas.h"

#include <esp_heap_caps.h>
#include <string.h>

#include "config.h"

namespace {

// RGB565 colour already byte-swapped for the big-endian panel bus.
inline uint16_t toBigEndian(uint16_t color) {
  return static_cast<uint16_t>((color >> 8) | (color << 8));
}

}  // namespace

EyesCanvas::EyesCanvas(int16_t w, int16_t h, DisplayDriver& display)
    : Adafruit_GFX(w, h), display_(display) {}

EyesCanvas::~EyesCanvas() {
  if (framebuffer_ != nullptr) {
    heap_caps_free(framebuffer_);
    framebuffer_ = nullptr;
  }
}

bool EyesCanvas::begin() {
  if (framebuffer_ != nullptr) {
    return true;
  }
  const size_t bytes = framebufferBytes();
  framebuffer_ = static_cast<uint8_t*>(
      heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (framebuffer_ == nullptr) {
    return false;
  }
  clearDisplay();
  return true;
}

uint16_t EyesCanvas::mapColor(uint16_t color) {
  return toBigEndian(color == 0 ? cfg::kColorBackground : cfg::kColorEyes);
}

void EyesCanvas::clearDisplay() {
  if (framebuffer_ != nullptr) {
    memset(framebuffer_, 0, framebufferBytes());
  }
}

void EyesCanvas::display() {
  if (framebuffer_ == nullptr || !display_.ready()) {
    lastFlushOk_ = false;
    ++flushFailures_;
    return;
  }
  lastFlushOk_ = display_.flush(framebuffer_, framebufferBytes());
  if (lastFlushOk_) {
    ++flushCount_;
  } else {
    ++flushFailures_;
  }
}

void EyesCanvas::storeRun(int32_t x, int32_t y, int32_t len, uint16_t beColor) {
  uint8_t* p = framebuffer_ +
               (static_cast<size_t>(y) * static_cast<size_t>(WIDTH) +
                static_cast<size_t>(x)) * 2u;
  const uint8_t hi = static_cast<uint8_t>(beColor >> 8);
  const uint8_t lo = static_cast<uint8_t>(beColor & 0xFF);
  for (int32_t i = 0; i < len; ++i) {
    *p++ = hi;
    *p++ = lo;
  }
}

void EyesCanvas::drawPixel(int16_t x, int16_t y, uint16_t color) {
  if (framebuffer_ == nullptr || x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT) {
    return;
  }
  storePixel(x, y, mapColor(color));
}

void EyesCanvas::fillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                          uint16_t color) {
  if (framebuffer_ == nullptr || w <= 0 || h <= 0) {
    return;
  }
  int32_t x0 = x;
  int32_t y0 = y;
  int32_t x1 = static_cast<int32_t>(x) + w;
  int32_t y1 = static_cast<int32_t>(y) + h;
  if (x0 < 0) {
    x0 = 0;
  }
  if (y0 < 0) {
    y0 = 0;
  }
  if (x1 > WIDTH) {
    x1 = WIDTH;
  }
  if (y1 > HEIGHT) {
    y1 = HEIGHT;
  }
  if (x0 >= x1 || y0 >= y1) {
    return;
  }
  const uint16_t be = mapColor(color);
  const int32_t len = x1 - x0;
  for (int32_t row = y0; row < y1; ++row) {
    storeRun(x0, row, len, be);
  }
}

void EyesCanvas::drawFastHLine(int16_t x, int16_t y, int16_t w,
                               uint16_t color) {
  fillRect(x, y, w, 1, color);
}

void EyesCanvas::drawFastVLine(int16_t x, int16_t y, int16_t h,
                               uint16_t color) {
  fillRect(x, y, 1, h, color);
}
