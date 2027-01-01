// Hardware pin map for Waveshare ESP32-S3-Touch-LCD-1.47 (ESP32-S3R8).
//
// Sources: Waveshare ESP32-S3-Touch-LCD-1.47 Arduino demos (01_gfx_helloworld,
// 03_lvgl_arduino_v8, 04_lvgl_battery, 05_lvgl_brightness) and the board
// schematic.  Every peripheral pin used by the firmware lives here so wiring
// mistakes are caught in one place.  See ../README.md for the wiring table.
#pragma once

#include <stdint.h>

namespace pins {

// --- On-board 1.47" IPS LCD (JD9853 controller, ST7789-compatible init) ----
constexpr uint8_t LcdDc = 45;    // data/command
constexpr uint8_t LcdCs = 21;    // chip select
constexpr uint8_t LcdSck = 38;   // SPI clock
constexpr uint8_t LcdMosi = 39;  // SPI MOSI
constexpr uint8_t LcdRst = 40;   // panel reset
constexpr uint8_t LcdBacklight = 46;  // backlight, PWM via LEDC

// --- On-board AXS5106L capacitive touch (I2C, 7-bit address 0x63) ---------
constexpr uint8_t TouchSda = 42;
constexpr uint8_t TouchScl = 41;
constexpr uint8_t TouchRst = 47;
constexpr uint8_t TouchInt = 48;
constexpr uint8_t TouchI2cAddr = 0x63;

// --- Battery sense: 200K/100K divider from BAT+ to GPIO12 ------------------
constexpr uint8_t BatteryAdc = 12;

// --- External INMP441 I2S MEMS microphone (left channel selected) ---------
// VDD -> 3V3, GND -> GND, L/R -> GND (left), SCK/WS/SD as below.
constexpr uint8_t MicSck = 4;   // BCLK / SCK
constexpr uint8_t MicWs = 5;    // LRCLK / WS
constexpr uint8_t MicSd = 6;    // serial data out of the microphone

// --- External MAX98357A I2S class-D mono amplifier -------------------------
// VIN -> VBAT (3.0-4.2 V), GND -> GND, SD -> VIN (enabled), GAIN floating
// (9 dB default), speaker across + / - BTL outputs.
constexpr uint8_t SpkBclk = 7;  // BCLK
constexpr uint8_t SpkLrc = 8;   // LRCLK / LRC
constexpr uint8_t SpkDin = 9;   // DIN (data into amplifier)

// Free GPIOs kept unused in the MVP: 1, 2, 10, 11.
// Do not use: 0 (BOOT), 19/20 (native USB), 26-37 (flash/OPI PSRAM),
// 43/44 (UART0), 3/45/46 (strapping).

}  // namespace pins
