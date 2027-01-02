#include "face_controller.h"

#include <Arduino.h>

#include "FluxGarage_RoboEyes.h"
#include "log.h"

// RoboEyes is header-only and defines non-inline globals (BGCOLOR/MAINCOLOR),
// so it is included only in this translation unit.
struct FaceController::EyesHolder {
  explicit EyesHolder(EyesCanvas& canvas) : eyes(canvas) {}
  RoboEyes<EyesCanvas> eyes;
};

namespace {

void applyMode(RoboEyes<EyesCanvas>& e, FaceMode mode) {
  // Reset transient animation state that is not part of every look.
  // RoboEyes keeps one-shot animation flags and toggles as public state; clear
  // them so an interrupted expression animation restarts cleanly next time.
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
    case FaceMode::Boot:
    case FaceMode::Idle:
      e.setMood(DEFAULT);
      e.open();
      e.setCuriosity(true);
      e.setAutoblinker(true, 2, 4);  // every 2..5 s
      e.setIdleMode(true, 2, 3);     // glance every 2..4 s
      break;
    case FaceMode::Listening:
      e.setMood(DEFAULT);
      e.open();
      e.setCuriosity(true);
      e.setAutoblinker(true, 2, 3);
      e.setIdleMode(true, 4, 3);  // occasional attentive glances
      break;
    case FaceMode::Thinking:
      e.setMood(DEFAULT);
      e.open();
      e.setPosition(N);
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

void updateFaceMotion(RoboEyes<EyesCanvas>& e, FaceMode mode,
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

}  // namespace

const char* faceModeName(FaceMode mode) {
  switch (mode) {
    case FaceMode::Boot:
      return "boot";
    case FaceMode::Idle:
      return "idle";
    case FaceMode::Listening:
      return "listening";
    case FaceMode::Thinking:
      return "thinking";
    case FaceMode::Speaking:
      return "speaking";
    case FaceMode::Laugh:
      return "laugh";
    case FaceMode::Confused:
      return "confused";
    case FaceMode::Retry:
      return "retry";
    case FaceMode::Quota:
      return "quota";
    case FaceMode::Sleeping:
      return "sleeping";
    case FaceMode::Auth:
      return "auth";
  }
  return "unknown";
}

FaceController::FaceController(DisplayDriver& display, int16_t width,
                               int16_t height)
    : display_(display),
      width_(width),
      height_(height),
      canvas_(width, height, display) {}

FaceController::~FaceController() {
  if (eyes_ != nullptr) {
    delete eyes_;
    eyes_ = nullptr;
  }
}

bool FaceController::begin() {
  if (begun_) {
    return true;
  }
  if (!canvas_.begin()) {
    logLine("face: PSRAM framebuffer allocation failed");
    return false;
  }

  QueueHandle_t q = xQueueCreate(1, sizeof(FaceMode));
  if (q == nullptr) {
    logLine("face: mode queue allocation failed");
    return false;
  }
  modeQueue_ = q;

  eyes_ = new EyesHolder(canvas_);
  if (eyes_ == nullptr) {
    logLine("face: RoboEyes allocation failed");
    return false;
  }

  FaceMode boot = FaceMode::Boot;
  xQueueOverwrite(static_cast<QueueHandle_t>(modeQueue_), &boot);
  requestedMode_.store(FaceMode::Boot);
  currentMode_.store(FaceMode::Boot);

  TaskHandle_t handle = nullptr;
  const BaseType_t ok = xTaskCreatePinnedToCore(
      taskEntry, "face", cfg::kFaceTaskStack, this, cfg::kFaceTaskPriority,
      &handle, cfg::kFaceTaskCore);
  if (ok != pdPASS) {
    logLine("face: task creation failed");
    return false;
  }
  task_ = handle;
  begun_ = true;
  return true;
}

void FaceController::requestMode(FaceMode mode) {
  if (!begun_) {
    return;
  }
  requestedMode_.store(mode);
  if (modeQueue_ != nullptr) {
    xQueueOverwrite(static_cast<QueueHandle_t>(modeQueue_), &mode);
  }
}

void FaceController::taskEntry(void* arg) {
  static_cast<FaceController*>(arg)->run();
}

void FaceController::run() {
  RoboEyes<EyesCanvas>& e = eyes_->eyes;

  // RoboEyes::begin() clears and flushes the canvas (backlight is still off).
  e.begin(width_, height_, cfg::kFaceFps);
  e.setWidth(cfg::kEyeWidth, cfg::kEyeWidth);
  e.setHeight(cfg::kEyeHeight, cfg::kEyeHeight);
  e.setBorderradius(cfg::kEyeRadius, cfg::kEyeRadius);
  e.setSpacebetween(cfg::kEyeSpacing);
  e.setScreenEdgeMargin(cfg::kFaceEdgeMargin);

  // RoboEyes derives its constructor defaults from a 128x64 display, so snap
  // the current/public geometry to the centred layout for 320x172 landscape.
  const int leftX = cfg::kEyeCenterX;
  const int topY = cfg::kEyeCenterY;
  const int rightX = leftX + cfg::kEyeWidth + cfg::kEyeSpacing;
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
  e.eyeLwidthCurrent = cfg::kEyeWidth;
  e.eyeRwidthCurrent = cfg::kEyeWidth;
  e.eyeLwidthNext = cfg::kEyeWidth;
  e.eyeRwidthNext = cfg::kEyeWidth;
  e.eyeLheightCurrent = 1;  // starts closed and opens smoothly
  e.eyeRheightCurrent = 1;
  e.eyeLheightNext = cfg::kEyeHeight;
  e.eyeRheightNext = cfg::kEyeHeight;
  e.eyeLborderRadiusCurrent = cfg::kEyeRadius;
  e.eyeRborderRadiusCurrent = cfg::kEyeRadius;
  e.spaceBetweenCurrent = cfg::kEyeSpacing;
  e.spaceBetweenNext = cfg::kEyeSpacing;
  e.setDisplayColors(0, 1);

  applyMode(e, FaceMode::Boot);
  currentMode_.store(FaceMode::Boot);

  // Draw the first real frame synchronously so the controller can enable the
  // backlight only after the display shows the eyes.
  e.drawEyes();
  if (canvas_.lastFlushOk()) {
    firstFrame_.store(true);
  }

  QueueHandle_t q = static_cast<QueueHandle_t>(modeQueue_);
  bool expressionMotionStarted = false;
  uint32_t expressionMotionStartedMs = 0;
  for (;;) {
    FaceMode next = FaceMode::Boot;
    if (xQueueReceive(q, &next, pdMS_TO_TICKS(cfg::kFaceLoopDelayMs)) ==
        pdTRUE) {
      currentMode_.store(next);
      expressionMotionStarted = false;
      applyMode(e, next);
    }
    updateFaceMotion(e, currentMode_.load(), expressionMotionStarted,
                     expressionMotionStartedMs, millis());
    e.update();
    if (!firstFrame_.load() && canvas_.lastFlushOk()) {
      firstFrame_.store(true);
      logLine("face: first frame displayed");
    }
  }
}
