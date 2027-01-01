// Project Buddy V2 firmware entry point (Waveshare ESP32-S3-Touch-LCD-1.47).
#include <Arduino.h>

#include "board_pins.h"
#include "config.h"
#include "controller.h"
#include "display_driver.h"
#include "face_controller.h"
#include "log.h"
#include "net_client.h"
#include "settings.h"
#include "touch_axs5106l.h"

namespace {

DisplayDriver gDisplay;
FaceController gFace(gDisplay, cfg::kDisplayWidth, cfg::kDisplayHeight);
audio::AudioEngine gAudio;
NetClient gNet;
TouchAxs5106l gTouch;
Controller gController(gDisplay, gFace, gAudio, gNet, gTouch);

}  // namespace

void setup() {
  Serial.begin(cfg::kSerialBaud);
  Serial.setTxTimeoutMs(0);
  logInit();
  delay(300);
  logLine("Project Buddy firmware %s", cfg::kFirmwareVersion);

  if (!psramFound()) {
    logLine("FATAL: PSRAM not detected");
    while (true) {
      delay(1000);
    }
  }

  logLine("display: init %s", gDisplay.begin() ? "ok" : "FAILED");
  if (gDisplay.begin()) {
    gFace.begin();
    gFace.requestMode(FaceMode::Boot);
  }

  gTouch.begin();
  gController.begin();
}

void loop() {
  gController.loop();
}
