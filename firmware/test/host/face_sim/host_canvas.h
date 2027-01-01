// Host-side software canvas for simulating RoboEyes on a laptop.
//
// Renders RoboEyes animation in a real window using Raylib (windowed mode).
// No ESP32, no PSRAM, no hardware dependencies.  Compiles with any C++17
// compiler that can link against Raylib.
//
// The canvas maintains a 320x172 pixel buffer (0 = background, 1 = eyes).
// RoboEyes draws into it via MinimalGFX primitives; display() flushes the
// buffer to a scaled Raylib window so you can actually see the face animate.
#pragma once

#include <cstdint>

#include "minimal_gfx.h"

class HostCanvas : public MinimalGFX {
 public:
  HostCanvas();
  ~HostCanvas() override = default;

  HostCanvas(const HostCanvas&) = delete;
  HostCanvas& operator=(const HostCanvas&) = delete;

  // Initialises the Raylib window.  Must be called before display().
  bool init();

  // MinimalGFX pure virtual: sets a pixel in the internal buffer.
  void drawPixel(int16_t x, int16_t y, uint16_t color) override;

  // RoboEyes display protocol: clears the buffer / renders one frame.
  void clearDisplay() override;
  void display() override;  // renders the buffer to the Raylib window

  // Returns true when the user closed the window or pressed Esc.
  bool shouldClose() const;

 private:
  static constexpr int16_t kWidth = 320;
  static constexpr int16_t kHeight = 172;
  static constexpr int kScale = 3;  // 3x scale => 960 x 516 window

  unsigned int paletteToColor(uint8_t index) const;

  uint8_t buf_[kWidth * kHeight];
  bool initialized_ = false;
};
