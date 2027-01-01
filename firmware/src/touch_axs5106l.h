// AXS5106L capacitive touch driver (I2C address 0x63) for the Waveshare
// ESP32-S3-Touch-LCD-1.47.  Polled every 15 ms with two-sample debounce; a
// tap is reported on the debounced press edge.
#pragma once

#include <stdint.h>

#include "touch_math.h"

struct TouchEvent {
  bool tapped = false;
  uint16_t x = 0;  // display coordinates (rotation 0)
  uint16_t y = 0;
  uint16_t rawX = 0;
  uint16_t rawY = 0;
  uint8_t points = 0;
};

class TouchAxs5106l {
 public:
  // Initialises I2C, resets the controller and reads its chip ID.
  bool begin();

  // Call frequently (>= every 5 ms).  Polls the controller at most every
  // cfg::kTouchPollMs and returns true when a debounced tap press edge occurs.
  bool poll(uint32_t nowMs, TouchEvent& event);

  bool chipPresent() const { return chipPresent_; }
  uint8_t chipId0() const { return chipId_[0]; }
  uint8_t chipId1() const { return chipId_[1]; }
  uint8_t chipId2() const { return chipId_[2]; }
  uint32_t i2cFaults() const { return i2cFaults_; }
  uint32_t reinitCount() const { return reinitCount_; }
  uint32_t readErrors() const { return i2cFaults_; }
  uint32_t packetsRead() const { return packetsRead_; }

 private:
  bool readRegister(uint8_t reg, uint8_t* data, size_t len);
  bool readChipId();
  void hardwareReset();
  void reinitBus();
  void resetDebounce();

  bool begun_ = false;
  bool chipPresent_ = false;
  uint8_t chipId_[3] = {0, 0, 0};

  uint32_t lastPollMs_ = 0;
  bool havePolled_ = false;
  bool rawDown_ = false;
  bool stableDown_ = false;
  uint8_t stableSamples_ = 2;
  uint8_t consecutiveFaults_ = 0;
  uint32_t reinitNotBeforeMs_ = 0;
  uint32_t i2cFaults_ = 0;
  uint32_t reinitCount_ = 0;
  uint32_t packetsRead_ = 0;
};
