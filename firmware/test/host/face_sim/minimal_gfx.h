// Minimal Adafruit_GFX-compatible base class for host-side RoboEyes simulation.
//
// Provides only the drawing primitives that RoboEyes actually uses:
//   drawPixel (pure virtual), fillRect, fillRoundRect, fillTriangle,
//   clearDisplay, display, startWrite, endWrite, writePixel, writeFillRect,
//   writeFastVLine, writeFastHLine, width, height.
//
// No Arduino.h, no Print, no String, no Wire.h, no SPI.h, no PROGMEM.
// Compiles with any C++17 compiler.
#pragma once

#include <cstdint>
#include <cmath>
#include <algorithm>

typedef uint8_t byte;

class MinimalGFX {
 public:
  MinimalGFX(int16_t w, int16_t h) : WIDTH(w), HEIGHT(h) {}
  virtual ~MinimalGFX() = default;

  MinimalGFX(const MinimalGFX&) = delete;
  MinimalGFX& operator=(const MinimalGFX&) = delete;

  // Pure virtual: subclass must implement pixel drawing.
  virtual void drawPixel(int16_t x, int16_t y, uint16_t color) = 0;

  // Virtual drawing operations (default implementations use drawPixel).
  virtual void writePixel(int16_t x, int16_t y, uint16_t color) {
    drawPixel(x, y, color);
  }

  virtual void writeFillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                             uint16_t color) {
    fillRect(x, y, w, h, color);
  }

  virtual void writeFastVLine(int16_t x, int16_t y, int16_t h,
                              uint16_t color) {
    fillRect(x, y, 1, h, color);
  }

  virtual void writeFastHLine(int16_t x, int16_t y, int16_t w,
                              uint16_t color) {
    fillRect(x, y, w, 1, color);
  }

  virtual void startWrite() {}
  virtual void endWrite() {}

  virtual void drawFastVLine(int16_t x, int16_t y, int16_t h,
                             uint16_t color) {
    fillRect(x, y, 1, h, color);
  }

  virtual void drawFastHLine(int16_t x, int16_t y, int16_t w,
                             uint16_t color) {
    fillRect(x, y, w, 1, color);
  }

  virtual void fillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                        uint16_t color) {
    if (w <= 0 || h <= 0) return;
    int32_t x0 = x;
    int32_t y0 = y;
    int32_t x1 = x0 + w;
    int32_t y1 = y0 + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > WIDTH) x1 = WIDTH;
    if (y1 > HEIGHT) y1 = HEIGHT;
    if (x0 >= x1 || y0 >= y1) return;
    for (int32_t row = y0; row < y1; ++row) {
      for (int32_t col = x0; col < x1; ++col) {
        drawPixel(col, row, color);
      }
    }
  }

  // Non-virtual: implemented in terms of virtual primitives.
  // RoboEyes calls this for eye bodies.
  void fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r,
                     uint16_t color) {
    if (w <= 0 || h <= 0) return;
    if (r > (w < h ? w : h) / 2) r = (w < h ? w : h) / 2;
    if (r <= 0) {
      fillRect(x, y, w, h, color);
      return;
    }

    startWrite();

    // Match Adafruit_GFX::fillRoundRect(): the center rectangle supplies the
    // full-height middle, and each circle helper fills a paired top/bottom
    // corner on one side. The helper's delta extends each corner vertically.
    writeFillRect(x + r, y, w - 2 * r, h, color);
    fillCircleHelper(x + w - r - 1, y + r, r, 1, h - 2 * r - 1, color);
    fillCircleHelper(x + r, y + r, r, 2, h - 2 * r - 1, color);

    endWrite();
  }

  // Non-virtual: implemented in terms of drawPixel.
  // RoboEyes calls this for eyelids.
  void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                    int16_t x2, int16_t y2, uint16_t color) {
    int16_t a, b, y, last;
    // Match Adafruit_GFX's integer scan conversion and edge inclusion.
    if (y0 > y1) {
      std::swap(y0, y1);
      std::swap(x0, x1);
    }
    if (y1 > y2) {
      std::swap(y2, y1);
      std::swap(x2, x1);
    }
    if (y0 > y1) {
      std::swap(y0, y1);
      std::swap(x0, x1);
    }

    startWrite();
    if (y0 == y2) {
      a = b = x0;
      if (x1 < a) a = x1;
      else if (x1 > b) b = x1;
      if (x2 < a) a = x2;
      else if (x2 > b) b = x2;
      writeFastHLine(a, y0, b - a + 1, color);
      endWrite();
      return;
    }

    const int16_t dx01 = x1 - x0, dy01 = y1 - y0;
    const int16_t dx02 = x2 - x0, dy02 = y2 - y0;
    const int16_t dx12 = x2 - x1, dy12 = y2 - y1;
    int32_t sa = 0, sb = 0;
    last = (y1 == y2) ? y1 : y1 - 1;

    for (y = y0; y <= last; ++y) {
      a = x0 + sa / dy01;
      b = x0 + sb / dy02;
      sa += dx01;
      sb += dx02;
      if (a > b) std::swap(a, b);
      writeFastHLine(a, y, b - a + 1, color);
    }

    sa = static_cast<int32_t>(dx12) * (y - y1);
    sb = static_cast<int32_t>(dx02) * (y - y0);
    for (; y <= y2; ++y) {
      a = x1 + sa / dy12;
      b = x0 + sb / dy02;
      sa += dx12;
      sb += dx02;
      if (a > b) std::swap(a, b);
      writeFastHLine(a, y, b - a + 1, color);
    }

    endWrite();
  }

  // RoboEyes display protocol (not part of standard GFX).
  virtual void clearDisplay() = 0;
  virtual void display() = 0;

  int16_t width() const { return WIDTH; }
  int16_t height() const { return HEIGHT; }

  const int16_t WIDTH;
  const int16_t HEIGHT;

 private:
  // Helper for drawing filled circle corners in fillRoundRect.
  void fillCircleHelper(int16_t x0, int16_t y0, int16_t r, int16_t corner,
                        int16_t h, uint16_t color) {
    int16_t f = 1 - r;
    int16_t ddF_x = 1;
    int16_t ddF_y = -2 * r;
    int16_t x = 0;
    int16_t y = r;
    int16_t px = x;
    int16_t py = y;

    ++h;

    while (x < y) {
      if (f >= 0) {
        y--;
        ddF_y += 2;
        f += ddF_y;
      }
      x++;
      ddF_x += 2;
      f += ddF_x;

      if (x < (y + 1)) {
        if (corner & 1) writeFastVLine(x0 + x, y0 - y, 2 * y + h, color);
        if (corner & 2) writeFastVLine(x0 - x, y0 - y, 2 * y + h, color);
      }
      if (y != py) {
        if (corner & 1) writeFastVLine(x0 + py, y0 - px, 2 * px + h, color);
        if (corner & 2) writeFastVLine(x0 - py, y0 - px, 2 * px + h, color);
        py = y;
      }
      px = x;
    }
  }
};
