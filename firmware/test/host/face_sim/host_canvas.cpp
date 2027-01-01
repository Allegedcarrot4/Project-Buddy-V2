#include "host_canvas.h"

#include <raylib.h>

HostCanvas::HostCanvas() : MinimalGFX(kWidth, kHeight) {
  clearDisplay();
}

bool HostCanvas::init() {
  if (initialized_) {
    return true;
  }
  InitWindow(kWidth * kScale, kHeight * kScale, "Project Buddy - Face Simulator");
  // No target FPS; we control timing with sleep_for in the run loop.
  initialized_ = true;
  return true;
}

void HostCanvas::drawPixel(int16_t x, int16_t y, uint16_t color) {
  int16_t cx = (x < 0) ? 0 : (x >= kWidth ? kWidth - 1 : x);
  int16_t cy = (y < 0) ? 0 : (y >= kHeight ? kHeight - 1 : y);
  // Palette index 0 = background, anything else = eyes.
  buf_[static_cast<size_t>(cy) * static_cast<size_t>(kWidth) +
       static_cast<size_t>(cx)] = (color == 0) ? 0u : 1u;
}

void HostCanvas::clearDisplay() {
  for (size_t i = 0; i < sizeof(buf_); ++i) {
    buf_[i] = 0;
  }
}

void HostCanvas::display() {
  if (!initialized_) {
    return;
  }

  BeginDrawing();
  ClearBackground(BLACK);

  // Draw only non-background pixels (eyes) as scaled squares.
  for (int16_t y = 0; y < kHeight; ++y) {
    for (int16_t x = 0; x < kWidth; ++x) {
      if (buf_[static_cast<size_t>(y) * static_cast<size_t>(kWidth) +
              static_cast<size_t>(x)] != 0) {
        DrawRectangle(x * kScale, y * kScale, kScale, kScale,
                      {0x40, 0xE7, 0xFF, 0xFF});  // bright cyan (R,G,B,A)
      }
    }
  }

  EndDrawing();
}

bool HostCanvas::shouldClose() const {
  return WindowShouldClose();
}
