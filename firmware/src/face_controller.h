// Owns the RoboEyes animation task (core 0) and maps buddy states to looks.
#pragma once

#include <stdint.h>

#include <atomic>

#include "config.h"
#include "display_driver.h"
#include "face_canvas.h"

class FaceController;

enum class FaceMode : uint8_t {
  Boot = 0,     // DEFAULT + autoblinker + idle gaze + curiosity
  Idle,         // same look as Boot
  Listening,    // open/attentive/curious with occasional glances
  Thinking,     // neutral, looking up then searching glances
  Speaking,     // HAPPY
  Laugh,        // HAPPY + center-first vertical bounce (~1 s)
  Confused,     // DEFAULT + anim_confused() (one-shot; controller holds ~1.1 s)
  Retry,        // TIRED (retry wait / re-upload)
  Quota,        // TIRED with eyes closed
  Sleeping,     // sleepy: eyes closed (network/TLS/service unavailable)
  Auth,         // ANGRY until API key is reconfigured
};

const char* faceModeName(FaceMode mode);

class FaceController {
 public:
  FaceController(DisplayDriver& display, int16_t width, int16_t height);
  ~FaceController();

  FaceController(const FaceController&) = delete;
  FaceController& operator=(const FaceController&) = delete;

  // Allocates the framebuffer and starts the face task.  The display driver
  // must already be initialised.
  bool begin();

  // Requests a look.  Latest request wins; callable from the controller task.
  void requestMode(FaceMode mode);

  FaceMode currentMode() const { return currentMode_.load(); }
  FaceMode requestedMode() const { return requestedMode_.load(); }
  bool hasFirstFrame() const { return firstFrame_.load(); }

 private:
  struct EyesHolder;
  static void taskEntry(void* arg);
  void run();

  DisplayDriver& display_;
  int16_t width_;
  int16_t height_;
  EyesCanvas canvas_;
  EyesHolder* eyes_ = nullptr;
  void* modeQueue_ = nullptr;
  void* task_ = nullptr;
  std::atomic<FaceMode> currentMode_{FaceMode::Boot};
  std::atomic<FaceMode> requestedMode_{FaceMode::Boot};
  std::atomic<bool> firstFrame_{false};
  bool begun_ = false;
};
