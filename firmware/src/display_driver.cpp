#include "display_driver.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "board_pins.h"
#include "config.h"

namespace {

struct InitCommand {
  uint8_t cmd;
  uint8_t len;
  uint8_t args[32];
  uint16_t delayAfterMs;
};

// Exact translation of Waveshare's lcd_reg_init() JD9853 sequence for the
// 1.47" 172x320 panel (driven in 320x172 landscape orientation).  0x2A sets
// the column window 0..319 and 0x2B the row window 34..205, matching the
// panel's 34-column RAM offset rotated 90 degrees.
const InitCommand kInitSequence[] = {
    {0x11, 0, {}, 120},  // sleep out
    {0xDF, 2, {0x98, 0x53}, 0},
    {0xB2, 1, {0x23}, 0},
    {0xB7, 4, {0x00, 0x47, 0x00, 0x6F}, 0},
    {0xBB, 6, {0x1C, 0x1A, 0x55, 0x73, 0x63, 0xF0}, 0},
    {0xC0, 2, {0x44, 0xA4}, 0},
    {0xC1, 1, {0x16}, 0},
    {0xC3, 8, {0x7D, 0x07, 0x14, 0x06, 0xCF, 0x71, 0x72, 0x77}, 0},
    {0xC4, 12,
     {0x00, 0x00, 0xA0, 0x79, 0x0B, 0x0A, 0x16, 0x79, 0x0B, 0x0A, 0x16, 0x82},
     0},
    {0xC8, 32,
     {0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17,
      0x12, 0x0D, 0x04, 0x00, 0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28,
      0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00},
     0},
    {0xD0, 5, {0x04, 0x06, 0x6B, 0x0F, 0x00}, 0},
    {0xD7, 2, {0x00, 0x30}, 0},
    {0xE6, 1, {0x14}, 0},
    {0xDE, 1, {0x01}, 0},
    {0xB7, 5, {0x03, 0x13, 0xEF, 0x35, 0x35}, 0},
    {0xC1, 3, {0x14, 0x15, 0xC0}, 0},
    {0xC2, 2, {0x06, 0x3A}, 0},
    {0xC4, 2, {0x72, 0x12}, 0},
    {0xBE, 1, {0x00}, 0},
    {0xDE, 1, {0x02}, 0},
    {0xE5, 3, {0x00, 0x02, 0x00}, 0},
    {0xE5, 3, {0x01, 0x02, 0x00}, 0},
    {0xDE, 1, {0x00}, 0},
    {0x35, 1, {0x00}, 0},
    {0x3A, 1, {0x05}, 0},  // 16-bit RGB565 pixel format
    {0x2A, 4, {0x00, 0x00, 0x01, 0x3F}, 0},  // columns 0..319 (landscape width)
    {0x2B, 4, {0x00, 0x22, 0x00, 0xCD}, 0},  // rows 34..205 (landscape height)
    {0xDE, 1, {0x02}, 0},
    {0xE5, 3, {0x00, 0x02, 0x00}, 0},
    {0xDE, 1, {0x00}, 0},
    {0x36, 1, {0x60}, 0},  // MADCTL: 90° rotation for landscape
    {0x21, 0, {}, 10},     // display inversion on
    {0x29, 0, {}, 20},     // display on
};

constexpr uint8_t kCmdCaset = 0x2A;
constexpr uint8_t kCmdRaset = 0x2B;
constexpr uint8_t kCmdRamwr = 0x2C;

}  // namespace

DisplayDriver::~DisplayDriver() {
  if (device_ != nullptr) {
    spi_bus_remove_device(device_);
    device_ = nullptr;
  }
  if (busReady_) {
    spi_bus_free(SPI2_HOST);
    busReady_ = false;
  }
  for (int i = 0; i < 2; ++i) {
    if (bounce_[i] != nullptr) {
      heap_caps_free(bounce_[i]);
      bounce_[i] = nullptr;
    }
  }
}

bool DisplayDriver::begin() {
  if (ready_) {
    return true;
  }

  pinMode(pins::LcdDc, OUTPUT);
  digitalWrite(pins::LcdDc, LOW);
  pinMode(pins::LcdRst, OUTPUT);
  digitalWrite(pins::LcdRst, HIGH);

  bounceSize_ = cfg::kDisplayFlushChunkBytes;
  for (int i = 0; i < 2; ++i) {
    bounce_[i] = static_cast<uint8_t*>(
        heap_caps_malloc(bounceSize_, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    if (bounce_[i] == nullptr) {
      log_e("display: DMA bounce buffer allocation failed");
      return false;
    }
  }

  spi_bus_config_t busCfg = {};
  busCfg.mosi_io_num = pins::LcdMosi;
  busCfg.miso_io_num = -1;
  busCfg.sclk_io_num = pins::LcdSck;
  busCfg.quadwp_io_num = -1;
  busCfg.quadhd_io_num = -1;
  busCfg.max_transfer_sz = static_cast<int>(bounceSize_);
  esp_err_t err = spi_bus_initialize(SPI2_HOST, &busCfg, SPI_DMA_CH_AUTO);
  if (err != ESP_OK) {
    log_e("display: spi_bus_initialize failed: %d", static_cast<int>(err));
    return false;
  }
  busReady_ = true;

  spi_device_interface_config_t devCfg = {};
  devCfg.clock_speed_hz = static_cast<int>(cfg::kDisplaySpiHz);
  devCfg.mode = 0;
  devCfg.spics_io_num = pins::LcdCs;
  devCfg.queue_size = 2;
  err = spi_bus_add_device(SPI2_HOST, &devCfg, &device_);
  if (err != ESP_OK) {
    log_e("display: spi_bus_add_device failed: %d", static_cast<int>(err));
    device_ = nullptr;
    return false;
  }
  deviceReady_ = true;

  // Hardware reset: keep reset low for 20 ms, then let the panel settle.
  digitalWrite(pins::LcdRst, HIGH);
  delay(10);
  digitalWrite(pins::LcdRst, LOW);
  delay(20);
  digitalWrite(pins::LcdRst, HIGH);
  delay(120);

  if (!runInitSequence()) {
    log_e("display: panel init sequence failed");
    return false;
  }

  // Backlight starts dark so garbage RAM is never shown.
  backlightAttached_ =
      ledcAttach(pins::LcdBacklight, cfg::kBacklightPwmHz, cfg::kBacklightPwmBits);
  if (backlightAttached_) {
    duty_ = 0;
    ledcWrite(pins::LcdBacklight, duty_);
  } else {
    log_e("display: backlight LEDC attach failed");
  }

  ready_ = true;
  return true;
}

bool DisplayDriver::sendCommand(uint8_t cmd) {
  if (!deviceReady_) {
    return false;
  }
  digitalWrite(pins::LcdDc, LOW);
  spi_transaction_t t = {};
  t.flags = SPI_TRANS_USE_TXDATA;
  t.length = 8;
  t.tx_data[0] = cmd;
  const esp_err_t err = spi_device_polling_transmit(device_, &t);
  return err == ESP_OK;
}

bool DisplayDriver::sendData(const uint8_t* data, size_t len) {
  if (!deviceReady_ || data == nullptr || len == 0) {
    return len == 0 && deviceReady_;
  }
  digitalWrite(pins::LcdDc, HIGH);
  spi_transaction_t t = {};
  if (len <= 4) {
    t.flags = SPI_TRANS_USE_TXDATA;
    t.length = len * 8;
    memcpy(t.tx_data, data, len);
  } else {
    t.length = len * 8;
    t.tx_buffer = data;
  }
  const esp_err_t err =
      spi_device_polling_transmit(device_, &t);
  return err == ESP_OK;
}

bool DisplayDriver::sendCommandWithData(uint8_t cmd, const uint8_t* data,
                                        size_t len) {
  if (!sendCommand(cmd)) {
    return false;
  }
  if (len == 0) {
    return true;
  }
  return sendData(data, len);
}

bool DisplayDriver::runInitSequence() {
  for (const InitCommand& step : kInitSequence) {
    if (!sendCommandWithData(step.cmd, step.args, step.len)) {
      return false;
    }
    if (step.delayAfterMs > 0) {
      delay(step.delayAfterMs);
    }
  }
  return true;
}

bool DisplayDriver::waitForResult() {
  spi_transaction_t* done = nullptr;
  const esp_err_t err = spi_device_get_trans_result(
      device_, &done, pdMS_TO_TICKS(cfg::kDisplayFlushTimeoutMs));
  return err == ESP_OK;
}

bool DisplayDriver::flush(const uint8_t* pixelsBe, size_t len) {
  if (!ready_ || pixelsBe == nullptr ||
      len != static_cast<size_t>(cfg::kDisplayWidth) *
                 static_cast<size_t>(cfg::kDisplayHeight) * 2u) {
    return false;
  }

  // Address window 34..205 x 0..319 (panel RAM column offset 34).
  static const uint8_t kCaset[] = {0x00, 0x00, 0x01, 0x3F};  // columns 0..319
  static const uint8_t kRaset[] = {0x00, 0x22, 0x00, 0xCD};  // rows 34..205
  if (!sendCommandWithData(kCmdCaset, kCaset, sizeof(kCaset)) ||
      !sendCommandWithData(kCmdRaset, kRaset, sizeof(kRaset))) {
    ++flushFailures_;
    return false;
  }
  if (!sendCommand(kCmdRamwr)) {
    ++flushFailures_;
    return false;
  }
  digitalWrite(pins::LcdDc, HIGH);

  const size_t totalChunks = (len + bounceSize_ - 1) / bounceSize_;
  size_t outstanding = 0;
  bool ok = true;

  for (size_t i = 0; i < totalChunks; ++i) {
    const int slot = static_cast<int>(i & 1u);
    if (outstanding >= 2) {
      if (!waitForResult()) {
        ok = false;
        break;
      }
      --outstanding;
    }
    const size_t offset = i * bounceSize_;
    const size_t n = (len - offset < bounceSize_) ? (len - offset) : bounceSize_;
    memcpy(bounce_[slot], pixelsBe + offset, n);

    memset(&trans_[slot], 0, sizeof(trans_[slot]));
    trans_[slot].length = n * 8u;
    trans_[slot].tx_buffer = bounce_[slot];
    const esp_err_t err = spi_device_queue_trans(
        device_, &trans_[slot], pdMS_TO_TICKS(cfg::kDisplayFlushTimeoutMs));
    if (err != ESP_OK) {
      ok = false;
      break;
    }
    ++outstanding;
  }

  // Always reap queued transactions so the driver stays consistent.
  while (outstanding > 0) {
    if (!waitForResult()) {
      ok = false;
      // A timed-out transaction cannot be reaped; leave the count at zero so
      // the next flush starts clean (the SPI driver marks the bus faulted).
      outstanding = 0;
      break;
    }
    --outstanding;
  }

  if (ok) {
    ++flushCount_;
  } else {
    ++flushFailures_;
  }
  return ok;
}

void DisplayDriver::setBacklight(uint16_t duty) {
  if (duty > cfg::kBacklightDutyMax) {
    duty = cfg::kBacklightDutyMax;
  }
  if (!backlightAttached_) {
    return;
  }
  if (duty == duty_) {
    return;
  }
  duty_ = duty;
  ledcWrite(pins::LcdBacklight, duty_);
}
