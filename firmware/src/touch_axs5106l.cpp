#include "touch_axs5106l.h"

#include <Arduino.h>
#include <Wire.h>

#include "board_pins.h"
#include "config.h"
#include "log.h"

namespace {

constexpr uint8_t kRegTouchData = 0x01;
constexpr uint8_t kRegChipId = 0x08;
constexpr size_t kTouchPacketLen = 14;  // gesture + count + two 6-byte points

}  // namespace

void TouchAxs5106l::hardwareReset() {
  pinMode(pins::TouchRst, OUTPUT);
  digitalWrite(pins::TouchRst, LOW);
  delay(200);
  digitalWrite(pins::TouchRst, HIGH);
  delay(300);
}

bool TouchAxs5106l::readRegister(uint8_t reg, uint8_t* data, size_t len) {
  if (data == nullptr || len == 0) {
    return false;
  }
  Wire.beginTransmission(pins::TouchI2cAddr);
  Wire.write(reg);
  if (Wire.endTransmission() != 0) {
    return false;
  }
  const int received =
      Wire.requestFrom(static_cast<int>(pins::TouchI2cAddr),
                       static_cast<int>(len));
  if (received != static_cast<int>(len) || Wire.available() < static_cast<int>(len)) {
    return false;
  }
  const size_t got = Wire.readBytes(data, len);
  return got == len;
}

bool TouchAxs5106l::readChipId() {
  uint8_t id[3] = {0, 0, 0};
  if (!readRegister(kRegChipId, id, sizeof(id))) {
    return false;
  }
  chipId_[0] = id[0];
  chipId_[1] = id[1];
  chipId_[2] = id[2];
  return true;
}

void TouchAxs5106l::resetDebounce() {
  rawDown_ = false;
  stableDown_ = false;
  stableSamples_ = cfg::kTouchDebounceSamples;
}

bool TouchAxs5106l::begin() {
  if (begun_) {
    return chipPresent_;
  }
  pinMode(pins::TouchInt, INPUT_PULLUP);
  Wire.begin(pins::TouchSda, pins::TouchScl, cfg::kTouchI2cHz);
  Wire.setTimeOut(50);
  hardwareReset();
  resetDebounce();
  consecutiveFaults_ = 0;
  chipPresent_ = readChipId();
  begun_ = true;
  if (chipPresent_) {
    logLine("touch: AXS5106L id %02X %02X %02X", chipId_[0], chipId_[1],
            chipId_[2]);
  } else {
    logLine("touch: no response from AXS5106L at 0x%02X", pins::TouchI2cAddr);
  }
  // Do not hit the bus again until the next poll interval.
  havePolled_ = true;
  lastPollMs_ = millis();
  return chipPresent_;
}

void TouchAxs5106l::reinitBus() {
  Wire.end();
  delay(5);
  pinMode(pins::TouchInt, INPUT_PULLUP);
  Wire.begin(pins::TouchSda, pins::TouchScl, cfg::kTouchI2cHz);
  Wire.setTimeOut(50);
  hardwareReset();
  chipPresent_ = readChipId();
  resetDebounce();
  ++reinitCount_;
  logLine("touch: bus reinit #%lu (%s)", static_cast<unsigned long>(reinitCount_),
          chipPresent_ ? "controller responding" : "still no response");
}

bool TouchAxs5106l::poll(uint32_t nowMs, TouchEvent& event) {
  event = TouchEvent();
  if (!begun_) {
    return false;
  }
  if (havePolled_ && (nowMs - lastPollMs_) < cfg::kTouchPollMs) {
    return false;
  }
  havePolled_ = true;
  lastPollMs_ = nowMs;

  uint8_t data[kTouchPacketLen] = {};
  const bool readOk = readRegister(kRegTouchData, data, sizeof(data));
  bool down = false;
  uint16_t rawX = 0;
  uint16_t rawY = 0;
  uint8_t points = 0;

  if (readOk) {
    ++packetsRead_;
    consecutiveFaults_ = 0;
    touch::RawPoint raw[2] = {};
    points = touch::decodePacket(data, sizeof(data), raw, 2);
    if (points > 0) {
      rawX = raw[0].x;
      rawY = raw[0].y;
      down = true;
    }
  } else {
    ++i2cFaults_;
    if (consecutiveFaults_ < 255) {
      ++consecutiveFaults_;
    }
    if (consecutiveFaults_ >= cfg::kTouchFaultBudget &&
        nowMs >= reinitNotBeforeMs_) {
      consecutiveFaults_ = 0;
      reinitNotBeforeMs_ = nowMs + cfg::kTouchReinitBackoffMs;
      reinitBus();
    }
    down = false;
  }

  // Debounce press/release: a new state must be seen in consecutive samples.
  if (down != rawDown_) {
    rawDown_ = down;
    stableSamples_ = 1;
  } else if (stableSamples_ < 255) {
    ++stableSamples_;
  }
  if (stableSamples_ >= cfg::kTouchDebounceSamples && stableDown_ != rawDown_) {
    stableDown_ = rawDown_;
    if (stableDown_) {
      const touch::Point mapped = touch::mapPoint(
          rawX, rawY, cfg::kDisplayWidth, cfg::kDisplayHeight, 0);
      event.tapped = true;
      event.rawX = rawX;
      event.rawY = rawY;
      event.points = points;
      if (mapped.valid) {
        event.x = mapped.x;
        event.y = mapped.y;
      }
    }
  }
  return event.tapped;
}
