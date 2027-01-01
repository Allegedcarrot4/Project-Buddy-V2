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

long random(long max) {
  return static_cast<long>(std::rand()) % max;
}

void initRandom() {
  std::srand(static_cast<unsigned int>(
      std::chrono::steady_clock::now().time_since_epoch().count()));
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

constexpr int16_t kDisplayWidth = 320;
constexpr int16_t kDisplayHeight = 172;
constexpr byte kEyeWidth = 36;
constexpr byte kEyeHeight = 36;
constexpr byte kEyeRadius = 8;
constexpr int16_t kEyeSpacing = 10;
constexpr int16_t kEyeCenterX =
    (kDisplayWidth - (2 * kEyeWidth + kEyeSpacing)) / 2;  // 119
constexpr int16_t kEyeCenterY =
    (kDisplayHeight - kEyeHeight) / 2;  // 68
constexpr int16_t kEyeRightX = kEyeCenterX + kEyeWidth + kEyeSpacing;  // 165

// Frame timing (30 fps).
constexpr uint32_t kFrameMs = 33;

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
      e.setAutoblinker(true, 2, 4);  // blink every 2-5s
      if (mode == FaceMode::Idle) {
        e.setIdleMode(true, 2, 3);   // gaze every 2-4s
      }
      break;
    }
    case FaceMode::Thinking:
      e.setMood(DEFAULT);
      e.open();
      e.setPosition(N);  // looking up
      e.setAutoblinker(true, 3, 2);
      break;
    case FaceMode::Speaking:
      e.setMood(HAPPY);
      e.open();
      break;
    case FaceMode::Laugh:
      e.setMood(HAPPY);
      e.open();
      e.anim_laugh();
      break;
    case FaceMode::Confused:
      e.setMood(DEFAULT);
      e.open();
      e.anim_confused();
      break;
    case FaceMode::Retry:
      e.setMood(TIRED);
      e.open();
      break;
    case FaceMode::Quota:
      e.setMood(TIRED);
      e.close();
      break;
    case FaceMode::Sleeping:
      e.setMood(DEFAULT);
      e.close();
      break;
    case FaceMode::Auth:
      e.setMood(ANGRY);
      e.open();
      e.setAutoblinker(true, 3, 2);
      break;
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
  snapGeometry(e);

  // Update window title to show current mode.
  std::string title = "Project Buddy - Face Simulator (" +
                      std::string(faceModeName(mode)) + ")";
  SetWindowTitle(title.c_str());

  std::cout << "=== Mode: " << faceModeName(mode)
            << " (" << frames << " frames) ===" << std::endl;

  for (uint32_t i = 0; i < frames; ++i) {
    if (canvas.shouldClose()) {
      std::cout << "Window closed by user." << std::endl;
      std::exit(0);
    }
    e.update();
    canvas.display();
    std::this_thread::sleep_for(std::chrono::milliseconds(kFrameMs));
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
  eyes.begin(kDisplayWidth, kDisplayHeight, 30);  // 30 fps
  eyes.setWidth(kEyeWidth, kEyeWidth);
  eyes.setHeight(kEyeHeight, kEyeHeight);
  eyes.setBorderradius(kEyeRadius, kEyeRadius);
  eyes.setSpacebetween(kEyeSpacing);

  // Draw an initial frame so the canvas is not blank.
  eyes.drawEyes();
  canvas.display();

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
