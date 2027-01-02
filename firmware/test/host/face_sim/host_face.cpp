// Host-side RoboEyes face simulator with visible window.
//
// Renders the Project Buddy V2 animated face in a real Raylib window so you
// can see it animate on your laptop.  No ESP32 hardware required.
//
// Usage:
//   ./face_sim                 - runs all face modes sequentially in a window
//   ./face_sim <mode> <frames> - runs a single mode for N frames, then exits
//
// Modes: idle, listening, thinking, speaking, laugh, confused,
//        retry, quota, sleeping, auth
//
// Controls:
//   Close window or press Esc to exit early.
//
// Build:
//   build.bat  (requires clang++ and raylib Win64 MinGW-w64 in raylib/)
//
// The first frame of each mode starts with eyes closed; they open smoothly
// - that is RoboEyes' intended behaviour, exactly matching the firmware.
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <chrono>

// Arduino's `byte` type is std::byte in C++17; RoboEyes expects uint8_t.
typedef uint8_t byte;

#include <raylib.h>
#include <FluxGarage_RoboEyes.h>

#include "config.h"
#include "host_canvas.h"
#include "minimal_gfx.h"

// ---------------------------------------------------------------------------
// Host stubs for Arduino functions used by RoboEyes.
// ---------------------------------------------------------------------------

namespace {

unsigned long g_millis_base = 0;

unsigned long millis() {
  using namespace std::chrono;
  auto now = steady_clock::now();
  auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count();
  return static_cast<unsigned long>(ms - g_millis_base);
}

void initRandom() {
  using namespace std::chrono;
  auto now = steady_clock::now();
  g_millis_base =
      static_cast<unsigned long>(duration_cast<milliseconds>(
                                     now.time_since_epoch()).count());
}

}  // namespace

// ---------------------------------------------------------------------------
// Face mode definitions.
// ---------------------------------------------------------------------------

enum class FaceMode : uint8_t {
  Idle,
  Listening,
  Thinking,
  Speaking,
  Laugh,
  Confused,
  Retry,
  Quota,
  Sleeping,
  Auth,
};

const char* faceModeName(FaceMode mode) {
  switch (mode) {
    case FaceMode::Idle: return "idle";
    case FaceMode::Listening: return "listening";
    case FaceMode::Thinking: return "thinking";
    case FaceMode::Speaking: return "speaking";
    case FaceMode::Laugh: return "laugh";
    case FaceMode::Confused: return "confused";
    case FaceMode::Retry: return "retry";
    case FaceMode::Quota: return "quota";
    case FaceMode::Sleeping: return "sleeping";
    case FaceMode::Auth: return "auth";
  }
  return "unknown";
}

// ---------------------------------------------------------------------------
// Geometry (matches firmware/src/config.h and face_controller.cpp).
// ---------------------------------------------------------------------------

constexpr int16_t kDisplayWidth = cfg::kDisplayWidth;
constexpr int16_t kDisplayHeight = cfg::kDisplayHeight;
constexpr byte kEyeWidth = cfg::kEyeWidth;
constexpr byte kEyeHeight = cfg::kEyeHeight;
constexpr byte kEyeRadius = cfg::kEyeRadius;
constexpr int16_t kEyeSpacing = cfg::kEyeSpacing;
constexpr int16_t kEyeCenterX = cfg::kEyeCenterX;
constexpr int16_t kEyeCenterY = cfg::kEyeCenterY;
constexpr int16_t kEyeRightX = kEyeCenterX + kEyeWidth + kEyeSpacing;  // 165

// ---------------------------------------------------------------------------
// Apply a face mode to a RoboEyes instance.
//
// Mirrors firmware/src/face_controller.cpp applyMode(), including clearing
// transient animation state so one-shot animations restart cleanly.
// ---------------------------------------------------------------------------

void applyMode(RoboEyes<HostCanvas>& e, FaceMode mode) {
  // Reset transient animation state so one-shot animations restart cleanly.
  e.setHFlicker(false, 0);
  e.setVFlicker(false, 0);
  e.hFlickerAlternate = false;
  e.vFlickerAlternate = false;
  e.laugh = false;
  e.laughToggle = true;
  e.confused = false;
  e.confusedToggle = true;
  e.setCuriosity(false);
  e.setIdleMode(false);
  e.setAutoblinker(false);
  e.setPosition(DEFAULT);
  e.setMood(DEFAULT);

  switch (mode) {
    case FaceMode::Idle:
    case FaceMode::Listening: {
      e.setMood(DEFAULT);
      e.open();
      e.setCuriosity(true);
      if (mode == FaceMode::Idle) {
        e.setAutoblinker(true, 2, 4);  // blink every 2-5s
        e.setIdleMode(true, 2, 3);   // gaze every 2-4s
      } else {
        e.setAutoblinker(true, 2, 3);
        e.setIdleMode(true, 4, 3);   // occasional attentive glances
      }
      break;
    }
    case FaceMode::Thinking:
      e.setMood(DEFAULT);
      e.open();
      e.setPosition(N);  // looking up
      e.setAutoblinker(true, 3, 2);
      e.setIdleMode(true, 2, 2);  // quicker searching glances
      break;
    case FaceMode::Speaking:
      e.setMood(HAPPY);
      e.open();
      e.setIdleMode(true, 3, 3);  // relaxed, conversational glances
      break;
    case FaceMode::Laugh:
      e.setMood(HAPPY);
      e.open();
      // The laugh bounce starts after the eyes finish gliding to center.
      break;
    case FaceMode::Confused:
      e.setMood(DEFAULT);
      e.open();
      // The shake starts after the eyes finish gliding to center.
      break;
    case FaceMode::Retry:
      e.setMood(TIRED);
      e.open();
      e.setIdleMode(true, 5, 3);  // slow, patient glances
      break;
    case FaceMode::Quota:
      e.setMood(TIRED);
      e.close();
      e.setIdleMode(true, 6, 3);  // restrained movement while waiting
      break;
    case FaceMode::Sleeping:
      e.setMood(DEFAULT);
      e.close();
      e.setIdleMode(true, 8, 4);  // very slow sleepy drift
      break;
    case FaceMode::Auth:
      e.setMood(ANGRY);
      e.open();
      e.setAutoblinker(true, 3, 2);
      e.setIdleMode(true, 3, 2);  // brief, suspicious side glances
      break;
  }

  // Hold the emotion's initial pose before the first autonomous glance.
  if (e.idle) {
    e.idleAnimationTimer = millis() +
        static_cast<unsigned long>(e.idleInterval) * 1000UL;
  }
}

void updateFaceMotion(RoboEyes<HostCanvas>& e, FaceMode mode,
                      bool& motionStarted, uint32_t& motionStartedMs,
                      uint32_t now) {
  const bool laughing = mode == FaceMode::Laugh;
  const bool confused = mode == FaceMode::Confused;
  if (!laughing && !confused) {
    motionStarted = false;
    return;
  }

  const int centerX = e.getScreenConstraint_X() / 2;
  const int centerY = e.getScreenConstraint_Y() / 2;
  e.eyeLxNext = centerX;
  if (!motionStarted) {
    int dx = e.eyeLx - centerX;
    int dy = e.eyeLy - centerY;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    if (dx > 2 || dy > 2) {
      e.eyeLyNext = centerY;
      return;
    }
    motionStarted = true;
    motionStartedMs = now;
  }

  if (laughing) {
    const uint32_t elapsed = now - motionStartedMs;
    if (elapsed < cfg::kLaughBounceMs) {
      const bool up = ((elapsed / cfg::kLaughBounceStepMs) & 1u) == 0;
      e.eyeLyNext = centerY + (up ? -cfg::kLaughBounceAmplitude
                                  : cfg::kLaughBounceAmplitude);
    } else {
      e.eyeLyNext = centerY;
    }
  } else {
    const uint32_t elapsed = now - motionStartedMs;
    if (elapsed < cfg::kConfusedShakeMs) {
      const bool left = ((elapsed / cfg::kConfusedShakeStepMs) & 1u) == 0;
      e.eyeLxNext = centerX + (left ? -cfg::kConfusedShakeAmplitude
                                    : cfg::kConfusedShakeAmplitude);
    }
    e.eyeLyNext = centerY;
  }
  if ((!laughing && now - motionStartedMs >= cfg::kConfusedShakeMs) ||
      (laughing && now - motionStartedMs >= cfg::kLaughBounceMs)) {
    e.eyeLxNext = centerX;
    e.eyeLyNext = centerY;
  }
}

// ---------------------------------------------------------------------------
// Snap RoboEyes geometry to the centred 172x320 layout.
// ---------------------------------------------------------------------------

void snapGeometry(RoboEyes<HostCanvas>& e) {
  const int leftX = kEyeCenterX;
  const int topY = kEyeCenterY;
  const int rightX = kEyeRightX;

  e.eyeLxDefault = leftX;
  e.eyeLxNext = leftX;
  e.eyeLx = leftX;
  e.eyeLyDefault = topY;
  e.eyeLyNext = topY;
  e.eyeLy = topY;
  e.eyeRxDefault = rightX;
  e.eyeRxNext = rightX;
  e.eyeRx = rightX;
  e.eyeRyDefault = topY;
  e.eyeRyNext = topY;
  e.eyeRy = topY;
  e.eyeLwidthCurrent = kEyeWidth;
  e.eyeRwidthCurrent = kEyeWidth;
  e.eyeLwidthNext = kEyeWidth;
  e.eyeRwidthNext = kEyeWidth;
  e.eyeLheightCurrent = 1;   // starts closed, opens smoothly
  e.eyeRheightCurrent = 1;
  e.eyeLheightNext = kEyeHeight;
  e.eyeRheightNext = kEyeHeight;
  e.eyeLborderRadiusCurrent = kEyeRadius;
  e.eyeRborderRadiusCurrent = kEyeRadius;
  e.spaceBetweenCurrent = kEyeSpacing;
  e.spaceBetweenNext = kEyeSpacing;
  e.setDisplayColors(0, 1);  // palette 0 = background, 1 = eyes
}

// ---------------------------------------------------------------------------
// Run a single face mode for a number of frames, rendering to window.
// ---------------------------------------------------------------------------

void runMode(RoboEyes<HostCanvas>& e, HostCanvas& canvas, FaceMode mode,
             uint32_t frames) {
  applyMode(e, mode);
  bool expressionMotionStarted = false;
  uint32_t expressionMotionStartedMs = 0;

  // Update window title to show current mode.
  std::string title = "Project Buddy - Face Simulator (" +
                      std::string(faceModeName(mode)) + ")";
  SetWindowTitle(title.c_str());

  std::cout << "=== Mode: " << faceModeName(mode)
            << " (" << frames << " frames) ===" << std::endl;

  uint32_t renderedFrames = 0;
  while (renderedFrames < frames) {
    if (canvas.shouldClose()) {
      std::cout << "Window closed by user." << std::endl;
      std::exit(0);
    }
    const unsigned long priorFrameTime = e.fpsTimer;
    updateFaceMotion(e, mode, expressionMotionStarted,
                     expressionMotionStartedMs,
                     static_cast<uint32_t>(millis()));
    e.update();
    if (e.fpsTimer != priorFrameTime) {
      ++renderedFrames;
    }
    std::this_thread::sleep_for(
        std::chrono::milliseconds(cfg::kFaceLoopDelayMs));
  }

  std::cout << std::endl;
}

// ---------------------------------------------------------------------------
// Parse a mode name from the command line.
// ---------------------------------------------------------------------------

bool parseMode(const char* name, FaceMode& out) {
  if (std::strcmp(name, "idle") == 0) {
    out = FaceMode::Idle;
    return true;
  }
  if (std::strcmp(name, "listening") == 0) {
    out = FaceMode::Listening;
    return true;
  }
  if (std::strcmp(name, "thinking") == 0) {
    out = FaceMode::Thinking;
    return true;
  }
  if (std::strcmp(name, "speaking") == 0) {
    out = FaceMode::Speaking;
    return true;
  }
  if (std::strcmp(name, "laugh") == 0) {
    out = FaceMode::Laugh;
    return true;
  }
  if (std::strcmp(name, "confused") == 0) {
    out = FaceMode::Confused;
    return true;
  }
  if (std::strcmp(name, "retry") == 0) {
    out = FaceMode::Retry;
    return true;
  }
  if (std::strcmp(name, "quota") == 0) {
    out = FaceMode::Quota;
    return true;
  }
  if (std::strcmp(name, "sleeping") == 0) {
    out = FaceMode::Sleeping;
    return true;
  }
  if (std::strcmp(name, "auth") == 0) {
    out = FaceMode::Auth;
    return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// Main.
// ---------------------------------------------------------------------------

int main(int argc, char* argv[]) {
  initRandom();

  HostCanvas canvas;
  if (!canvas.init()) {
    std::cerr << "Failed to initialize Raylib window" << std::endl;
    return 1;
  }

  RoboEyes<HostCanvas> eyes(canvas);

  // Initialize RoboEyes with firmware geometry.
  eyes.begin(kDisplayWidth, kDisplayHeight, cfg::kFaceFps);
  eyes.setWidth(kEyeWidth, kEyeWidth);
  eyes.setHeight(kEyeHeight, kEyeHeight);
  eyes.setBorderradius(kEyeRadius, kEyeRadius);
  eyes.setSpacebetween(kEyeSpacing);
  eyes.setScreenEdgeMargin(cfg::kFaceEdgeMargin);
  snapGeometry(eyes);

  // Draw an initial frame so the canvas is not blank.
  eyes.drawEyes();

  if (argc >= 3) {
    // Single mode: ./face_sim <mode> <frames>
    FaceMode mode;
    if (!parseMode(argv[1], mode)) {
      std::cerr << "Unknown mode: " << argv[1] << std::endl;
      std::cerr << "Valid modes: idle listening thinking speaking laugh "
                   "confused retry quota sleeping auth" << std::endl;
      return 1;
    }
    uint32_t frames = static_cast<uint32_t>(std::atoi(argv[2]));
    if (frames == 0) {
      frames = 100;
    }
    runMode(eyes, canvas, mode, frames);
    return 0;
  }

  // Run all modes sequentially, repeating forever until the window closes.
  for (;;) {
    runMode(eyes, canvas, FaceMode::Idle, 150);
    runMode(eyes, canvas, FaceMode::Listening, 100);
    runMode(eyes, canvas, FaceMode::Thinking, 100);
    runMode(eyes, canvas, FaceMode::Speaking, 100);
    runMode(eyes, canvas, FaceMode::Laugh, 60);   // ~2s at 30fps
    runMode(eyes, canvas, FaceMode::Confused, 60); // ~2s at 30fps
    runMode(eyes, canvas, FaceMode::Retry, 100);
    runMode(eyes, canvas, FaceMode::Quota, 100);
    runMode(eyes, canvas, FaceMode::Sleeping, 100);
    runMode(eyes, canvas, FaceMode::Auth, 100);
    runMode(eyes, canvas, FaceMode::Idle, 100);   // return to idle

    if (canvas.shouldClose()) {
      break;
    }
  }

  std::cout << "Face simulation complete." << std::endl;
  return 0;
}
