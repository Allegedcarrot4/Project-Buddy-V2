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
    int16_t x0 = clamp(x, 0, WIDTH - 1);
    int16_t y0 = clamp(y, 0, HEIGHT - 1);
    int16_t x1 = clamp(x + w - 1, 0, WIDTH - 1);
    int16_t y1 = clamp(y + h - 1, 0, HEIGHT - 1);
    if (x0 > x1 || y0 > y1) return;
    for (int16_t row = y0; row <= y1; ++row) {
      for (int16_t col = x0; col <= x1; ++col) {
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

    // Center rectangle.
    writeFillRect(x + r, y, w - 2 * r, h, color);
    // Left and right strips (excluding corners).
    writeFillRect(x, y + r, r, h - 2 * r, color);
    writeFillRect(x + w - r, y + r, r, h - 2 * r, color);

    // Four corner circles.
    int16_t x0 = x + r;
    int16_t y0 = y + r;
    int16_t x1 = x + w - r - 1;
    int16_t y1 = y + h - r - 1;

    // Top-left corner.
    fillCircleHelper(x0, y0, r, 1, h - 2 * r - 1, color);
    // Top-right corner.
    fillCircleHelper(x1, y0, r, 2, h - 2 * r - 1, color);
    // Bottom-left corner.
    fillCircleHelper(x0, y1, r, 1, h - 2 * r - 1, color);
    // Bottom-right corner.
    fillCircleHelper(x1, y1, r, 2, h - 2 * r - 1, color);

    endWrite();
  }

  // Non-virtual: implemented in terms of drawPixel.
  // RoboEyes calls this for eyelids.
  void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                    int16_t x2, int16_t y2, uint16_t color) {
    // Sort vertices by Y: y0 <= y1 <= y2.
    if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); }
    if (y1 > y2) { std::swap(x1, x2); std::swap(y1, y2); }
    if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); }

    if (y0 == y2) {
      // All points on same horizontal line - nothing to fill.
      return;
    }

    startWrite();

    auto dxdy = [](int16_t x1, int16_t y1, int16_t x2, int16_t y2) -> float {
      if (y2 == y1) return 0.0f;
      return static_cast<float>(x2 - x1) / static_cast<float>(y2 - y1);
    };

    float dx01 = dxdy(x0, y0, x1, y1);
    float dx02 = dxdy(x0, y0, x2, y2);
    float dx12 = dxdy(x1, y1, x2, y2);

    // Top triangle (y0 to y1).
    if (y1 > y0) {
      float xa = static_cast<float>(x0);
      float xb = static_cast<float>(x0);
      for (int16_t y = y0; y <= y1; ++y) {
        int16_t xstart = clamp(static_cast<int16_t>(std::floor(xa)), 0, WIDTH - 1);
        int16_t xend = clamp(static_cast<int16_t>(std::floor(xb)), 0, WIDTH - 1);
        if (xstart > xend) std::swap(xstart, xend);
        for (int16_t x = xstart; x <= xend; ++x) {
          writePixel(x, y, color);
        }
        xa += dx01;
        xb += dx02;
      }
    }

    // Bottom triangle (y1 to y2).
    if (y2 > y1) {
      float xa = static_cast<float>(x1);
      float xb = static_cast<float>(x0) + dx02 * static_cast<float>(y1 - y0);
      for (int16_t y = y1; y <= y2; ++y) {
        int16_t xstart = clamp(static_cast<int16_t>(std::floor(xa)), 0, WIDTH - 1);
        int16_t xend = clamp(static_cast<int16_t>(std::floor(xb)), 0, WIDTH - 1);
        if (xstart > xend) std::swap(xstart, xend);
        for (int16_t x = xstart; x <= xend; ++x) {
          writePixel(x, y, color);
        }
        xa += dx12;
        xb += dx02;
      }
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
  static int16_t clamp(int16_t v, int16_t lo, int16_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
  }

  // Helper for drawing filled circle corners in fillRoundRect.
  void fillCircleHelper(int16_t x0, int16_t y0, int16_t r, int16_t corner,
                        int16_t h, uint16_t color) {
    int16_t f = 1 - r;
    int16_t ddF_x = 1;
    int16_t ddF_y = -2 * r;
    int16_t x = 0;
    int16_t y = r;

    while (x < y) {
      if (f >= 0) {
        y--;
        ddF_y += 2;
        f += ddF_y;
      }
      x++;
      ddF_x += 2;
      f += ddF_x;

      if (corner & 0x1) {
        writeFastVLine(x0 + x, y0 - y, 2 * y + 1 + h, color);
        writeFastVLine(x0 + y, y0 - x, 2 * x + 1 + h, color);
      }
      if (corner & 0x2) {
        writeFastVLine(x0 - x, y0 - y, 2 * y + 1 + h, color);
        writeFastVLine(x0 - y, y0 - x, 2 * x + 1 + h, color);
      }
    }
  }
};
