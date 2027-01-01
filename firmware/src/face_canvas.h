// In-memory RGB565 canvas used by RoboEyes.
//
// Adafruit_GFX supplies fillRoundRect()/fillTriangle(); this class overrides
// the pixel primitives so drawing lands in a PSRAM framebuffer stored in
// big-endian RGB565 byte order (the wire format of the JD9853 panel).
// RoboEyes drives a 1-bit palette (0 = background, 1 = eyes).
#pragma once

#include <Adafruit_GFX.h>
#include <stddef.h>
#include <stdint.h>

#include "display_driver.h"

class EyesCanvas : public Adafruit_GFX {
 public:
  EyesCanvas(int16_t w, int16_t h, DisplayDriver& display);
  ~EyesCanvas();

  EyesCanvas(const EyesCanvas&) = delete;
  EyesCanvas& operator=(const EyesCanvas&) = delete;

  // Allocates the framebuffer in PSRAM and clears it to the background colour.
  bool begin();
  bool ready() const { return framebuffer_ != nullptr; }

  // RoboEyes display protocol.
  void clearDisplay();
  void display();

  // Adafruit_GFX primitives.
  void drawPixel(int16_t x, int16_t y, uint16_t color) override;
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                uint16_t color) override;
  void drawFastHLine(int16_t x, int16_t y, int16_t w,
                     uint16_t color) override;
  void drawFastVLine(int16_t x, int16_t y, int16_t h,
                     uint16_t color) override;

  const uint8_t* framebuffer() const { return framebuffer_; }
  size_t framebufferBytes() const {
    return static_cast<size_t>(WIDTH) * static_cast<size_t>(HEIGHT) * 2u;
  }

  bool lastFlushOk() const { return lastFlushOk_; }
  uint32_t flushCount() const { return flushCount_; }
  uint32_t flushFailures() const { return flushFailures_; }

 private:
  static uint16_t mapColor(uint16_t color);
  inline void storePixel(int32_t x, int32_t y, uint16_t beColor) {
    uint8_t* p = framebuffer_ + (static_cast<size_t>(y) * static_cast<size_t>(WIDTH) +
                                 static_cast<size_t>(x)) * 2u;
    p[0] = static_cast<uint8_t>(beColor >> 8);
    p[1] = static_cast<uint8_t>(beColor & 0xFF);
  }
  inline void storeRun(int32_t x, int32_t y, int32_t len, uint16_t beColor);

  DisplayDriver& display_;
  uint8_t* framebuffer_ = nullptr;
  bool lastFlushOk_ = false;
  uint32_t flushCount_ = 0;
  uint32_t flushFailures_ = 0;
};
