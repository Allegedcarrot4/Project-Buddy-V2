// JD9853 172x320 IPS panel driver for the Waveshare ESP32-S3-Touch-LCD-1.47.
//
// Transport: ESP-IDF SPI master (SPI2_HOST), 40 MHz, write-only.  The panel
// init sequence mirrors Waveshare's reference firmware (see README.md).  The
// framebuffer lives in PSRAM; pixels are staged through two internal
// DMA-capable bounce buffers so PSRAM is never handed to the SPI DMA engine.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <driver/spi_master.h>

class DisplayDriver {
 public:
  DisplayDriver() = default;
  ~DisplayDriver();

  DisplayDriver(const DisplayDriver&) = delete;
  DisplayDriver& operator=(const DisplayDriver&) = delete;

  // Initialises SPI, resets the panel, runs the init sequence and attaches the
  // LEDC backlight with duty 0 (panel stays dark until setBacklight()).
  bool begin();

  // Sends a full 172x320 RGB565 big-endian frame.  `pixelsBe` must contain
  // 110080 bytes.  Returns false on any SPI error.
  bool flush(const uint8_t* pixelsBe, size_t len);

  // Backlight PWM duty (0..1023).  Clamped to the 10-bit range.
  void setBacklight(uint16_t duty);
  uint16_t backlightDuty() const { return duty_; }

  bool ready() const { return ready_; }
  uint32_t flushCount() const { return flushCount_; }
  uint32_t flushFailures() const { return flushFailures_; }

 private:
  bool sendCommand(uint8_t cmd);
  bool sendData(const uint8_t* data, size_t len);
  bool sendCommandWithData(uint8_t cmd, const uint8_t* data, size_t len);
  bool runInitSequence();
  bool waitForResult();

  spi_device_handle_t device_ = nullptr;
  bool busReady_ = false;
  bool deviceReady_ = false;
  bool ready_ = false;

  uint8_t* bounce_[2] = {nullptr, nullptr};
  spi_transaction_t trans_[2] = {};
  size_t bounceSize_ = 0;

  uint16_t duty_ = 0;
  bool backlightAttached_ = false;
  uint32_t flushCount_ = 0;
  uint32_t flushFailures_ = 0;
};
