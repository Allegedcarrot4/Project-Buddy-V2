# Project Buddy V2 Firmware

Firmware for the **Waveshare ESP32-S3-Touch-LCD-1.47** board, part of the
Project Buddy V2 robot companion system.  Implements RoboEyes-style animated
eyes on the on-board LCD, INMP441 microphone input, MAX98357A speaker output,
and HTTPS voice-turn interaction with the deployed Fly.io backend.

## Hardware

### Board
- Waveshare ESP32-S3-Touch-LCD-1.47 (ESP32-S3R8, 16 MB flash, 8 MB OPI PSRAM)
- 1.47" IPS LCD, 320×172 (landscape), 262K color, JD9853 controller
- On-board AXS5106L capacitive touch (I2C 0x63)
- On-board battery voltage divider on GPIO12

### Peripherals
| Function | Device | Pins | Notes |
|----------|--------|------|-------|
| LCD DC | JD9853 | GPIO 45 | Data/command select |
| LCD CS | JD9853 | GPIO 21 | SPI chip select |
| LCD SCK | JD9853 | GPIO 38 | SPI clock |
| LCD MOSI | JD9853 | GPIO 39 | SPI data out |
| LCD RST | JD9853 | GPIO 40 | Panel reset |
| LCD Backlight | PWM | GPIO 46 | LEDC, 5 kHz, 10-bit |
| Touch SDA | AXS5106L | GPIO 42 | I2C data |
| Touch SCL | AXS5106L | GPIO 41 | I2C clock |
| Touch RST | AXS5106L | GPIO 47 | Controller reset |
| Touch INT | AXS5106L | GPIO 48 | Interrupt (unused in polled mode) |
| Battery ADC | Divider 200K/100K | GPIO 12 | ×3.0 scale |
| MIC SCK | INMP441 | GPIO 4 | I2S RX clock |
| MIC WS | INMP441 | GPIO 5 | I2S word select |
| MIC SD | INMP441 | GPIO 6 | I2S data (L/R→GND = left) |
| SPK BCLK | MAX98357A | GPIO 7 | I2S TX clock |
| SPK LRC | MAX98357A | GPIO 8 | I2S word select |
| SPK DIN | MAX98357A | GPIO 9 | I2S data (SD→VIN enabled) |

Speaker: 8 Ω, ≈0.5–1 W, connected across the MAX98357A BTL outputs.

Battery: 300–500 mAh LiPo with JST connector matching the board.

Free GPIOs: 1, 2, 10, 11 (unused in MVP).

### Wiring Summary
```
ESP32-S3      LCD (JD9853)      Touch (AXS5106L)   Mic (INMP441)   Amp (MAX98357A)
--------      --------------      -----------------   -------------   -------------
GPIO 45       DC                                 
GPIO 21       CS                                  
GPIO 38       SCK                                
GPIO 39       MOSI                               
GPIO 40       RST                                
GPIO 46       BL (PWM)                           
GPIO 42                   SDA                                 
GPIO 41                   SCL                                 
GPIO 47                   RST                                 
GPIO 48                   INT                                 
GPIO 12         BAT+ (via divider)                        
GPIO 4                                  SCK                              
GPIO 5                                  WS                               
GPIO 6                                  SD                               
GPIO 7                                           BCLK                             
GPIO 8                                           LRC                              
GPIO 9                                           DIN                              
```

## Build System

PlatformIO with Arduino framework.  Build and flash entirely via PlatformIO
(`pio`); the Arduino IDE is **not** used.

### Prerequisites
- PlatformIO Core 6.x installed (`pio` on PATH, or use the full path:
  `%USERPROFILE%\.platformio\penv\Scripts\pio.exe` on Windows)
- The `espressif32@9.0.0` platform and Arduino framework are installed
  (pulled automatically on first build)

### Build
```bash
cd firmware
pio run
```

This produces `.pio/build/waveshare_esp32_s3_touch_lcd_147/firmware.bin`.

### Flash
```bash
pio run --target upload
```
The board must be in bootloader mode (hold BOOT, press RESET, release BOOT)
or use the auto-reset circuit if wired.

### Monitor
```bash
pio device monitor
```
Baud: 115200.

### Native/Host Unit Tests
Pure-logic modules (validation, WAV, HTTP, protocol, touch mapping, audio
conversion) are compiled and tested on the host with clang:

```bash
cd firmware/test/host
clang++ -std=c++17 -O2 -I../src -I. \
  -I.pio/libdeps/waveshare_esp32_s3_touch_lcd_147/ArduinoJson/src \
  test_validation.cpp ../src/validation.cpp -o test_validation
./test_validation
```
Repeat for `test_wav`, `test_http`, `test_touch`, `test_audio`, `test_protocol`.

## Provisioning

On first boot, no Wi-Fi or API key is configured.  Connect via the serial
console (115200 baud) and run:

```
wifi <ssid> "<password>"
apikey <your-api-key>
baseurl https://project-buddy-v2.fly.dev
```

Settings are stored in NVS (Preferences namespace `buddy`) and persist across
reboots.  Use `clearwifi`, `clearapikey`, or `clearall confirm` to reset.
The `status` command shows current configuration (secrets are redacted).

### Serial Commands
| Command | Description |
|---------|-------------|
| `help` | List all commands |
| `status` | Show system state, network, battery, memory |
| `wifi <ssid> <pass>` | Configure Wi-Fi credentials |
| `apikey <key>` | Configure backend API key |
| `baseurl <https-url>` | Configure backend base URL |
| `clearwifi` | Clear Wi-Fi credentials |
| `clearapikey` | Clear API key |
| `clearall confirm` | Clear all settings |
| `reconnect` | Force Wi-Fi reconnection |
| `time` | Show SNTP-synchronized time |
| `selftest` | Run hardware self-test |
| `tone` | Play 440 Hz test tone |
| `mictest` | Record and play back 2 s of audio |
| `reboot` | Reboot the device |

Quoted arguments support spaces in SSIDs/passwords.

## Face Mapping

RoboEyes animated eyes are mapped to system states:

| State | Look | Behavior |
|-------|------|----------|
| Boot / Idle | DEFAULT | Autoblinker + idle gaze + curiosity |
| Listening | DEFAULT | Attentive, curious, occasional glances |
| Thinking | DEFAULT | Starts looking up, then searches with quicker glances |
| Speaking | HAPPY | Eyes open, smiling |
| Laugh | HAPPY + center-first vertical bounce | One-shot bounce, ~1 s, then idle |
| Confused | DEFAULT + center-first horizontal shake | One-shot shake, ~1.1 s, then idle |
| Retry | TIRED | Waiting to retry (max 2 attempts) |
| Quota | TIRED + closed | GPU quota exceeded, stop retrying |
| Sleeping | DEFAULT + closed | Service unavailable, wake on tap |
| Auth | ANGRY | Invalid API key, until reconfigured |

### Display Geometry (320×172 landscape)
- Eye size: 36×36 px, border radius 8
- Eye spacing: 10 px
- Gaze targets stay at least 8 px from the display edge
- Centered at (119, 68)
- Colors: background black (0x0000), eyes pure white (0xFFFF)

## Behavior

1. **Idle**: Face shows idle animation.  Tap the screen to start listening.
2. **Listening**: Records audio (max 15 s, min 600 ms).  Tap again to cancel.
3. **Thinking**: Uploads recording to `POST /v1/ai-voice-turn`. Waits for the backend to transcribe speech, generate a reply through NVIDIA NIM, and synthesize the reply audio.
4. **Speaking**: Downloads reply audio from `audio_url`, plays it on the speaker.
5. **Laugh**: After playback, shows laugh animation for ~1 s, returns to idle.
6. **Errors**: Confused animation (~1.1 s), then idle.
7. **Retry**: Transient errors (GPU unavailable, cold start, rate limit) retry
   automatically, max 2 attempts, with `retry_after` delay.
8. **Quota**: GPU quota exceeded — tired face, eyes closed, no retry.
9. **Auth**: Invalid API key — angry face, until key is reconfigured.
10. **Sleeping**: Service unavailable — sleeping face, wake on tap.

### Audio
- Capture: 16 kHz mono 16-bit WAV via INMP441 (I2S RX)
- Playback: 8–48 kHz mono/stereo 16-bit WAV via MAX98357A (I2S TX)
- Volume: 0.80 ceiling, 10 ms ramps, 5 ms fade-out on interrupt
- Max recording: 15 seconds; minimum: 600 ms

### Battery
- Polled every 2 s via GPIO12 ADC (×3.0 divider scale)
- Low threshold: 3400 mV, clear: 3550 mV
- Below 1500 mV: no battery detected
- Low battery reduces backlight to ~31%

### Backlight
- Active: 100% (1023)
- Dims to ~6% (64) after 30 s of no touch
- Wakes on any touch

## TLS Security

- **CA Pinning**: ISRG Root X1 (Let's Encrypt) is the sole trust anchor.
  `setInsecure()` is never called.
- **SNTP**: Time is synchronized before any TLS connection (epoch must be ≥
  2025-01-01 for certificate validity checks).
- **Timeouts**: 20 s TLS handshake, 5 s post-connect IO, operation deadlines
  of 165 s (voice turn) and 90 s (audio download).
- **Audio URL validation**: Must be `https://`, same host+port as the
  configured base, and path `/v1/audio/<single-segment>`.

If the backend's TLS chain changes away from ISRG Root X1, update
`src/root_ca.h` with the new anchor.

## First Power-On / Hardware Bring-Up

1. **Connect power** — Plug in USB-C (or connect the LiPo battery).  The backlight
   should stay dark until the first frame is drawn.
2. **Open the serial monitor** — `pio device monitor` at 115200 baud.  You should
   see `Project Buddy firmware 1.0.0` followed by `PSRAM found`, `display: init ok`,
   `face: task started`, and `display: backlight on`.
3. **Provision Wi-Fi** — Run `wifi <ssid> "<password>"` then `apikey <your-api-key>`.
   The `selftest` command verifies PSRAM, display, touch, and TLS readiness.
4. **Tap the screen** — A tap on the LCD should transition the face from Idle to
   Listening, then Thinking (if Wi-Fi and API key are configured), then Speaking
   (when the backend replies).

If anything doesn't work, see the Troubleshooting section below.

## Troubleshooting

| Symptom | Likely Cause | Fix |
|---------|-------------|-----|
| Display stays dark | Backlight duty is 0 until first frame | Wait for `display: backlight on` in serial log; if never appears, check `display: init` result |
| No face on screen | PSRAM framebuffer allocation failed | Confirm `psramFound()` returns true in serial log |
| Touch not responding | AXS5106L not detected at 0x63 | Check `selftest` output for "touch chip: present"; verify I2C wiring (SDA 42, SCL 41) |
| No audio from speaker | I2S TX not configured or volume muted | Check `audio: engine started` in serial log; try `tone` command |
| TLS handshake fails | Time not synced (SNTP) | Wait for `net: SNTP synced`; ensure Wi-Fi has internet access |
| `auth_required` state | API key missing or invalid | Run `apikey <key>` and verify with `status` |
| `quota_reached` state | GPU quota exceeded | Stop retrying; wait for `retry_after` or reconfigure |
| Wi-Fi won't connect | Wrong SSID/password | Run `wifi <ssid> "<pass>"` again; check `reconnect` |

## Repository & Deployment

Firmware changes are built and flashed **locally** via PlatformIO.  They do **not**
trigger Fly.io auto-deploys — only changes to `backend/` affect the live backend
at `https://project-buddy-v2.fly.dev`.  The two are independent repositories in
the same git repo but deploy separately.

## License & GPL Compliance

This firmware bundles **RoboEyes v1.1.2** by FluxGarage, licensed under
**GPL-3.0**.  See `lib/RoboEyes/LICENSE.txt` and `lib/RoboEyes/README.md`.

Because RoboEyes is GPL-3.0, distributing this firmware (including compiled
binaries) requires making the complete corresponding source available under the
same license.  The rest of the firmware is original Project Buddy V2 code.

## Security

- The live API key (`.project-buddy-api-key.txt`) and Wi-Fi passwords are
  provisioned at runtime via the serial console and stored in NVS on the device.
  **Never commit them to git.**
- API keys and Wi-Fi passwords are redacted (`***`) in all serial log output.
- `include/secrets.h` is gitignored and must not be created with real credentials.


## Memory Layout

| Region | Size | Usage |
|--------|------|-------|
| Flash | 16 MB | 3 MB APP + 9.9 MB FATFS (`esp_sr_16.csv`) |
| PSRAM | 8 MB | Framebuffer (110 KB), record WAV (480 KB), playback (2 MiB) |
| Framebuffer | 320×172×2 = 110,080 B | RGB565 big-endian, in PSRAM |

## Development Notes

- Arduino_GFX is **not** used; the LCD is driven by a custom JD9853 SPI
  driver (`src/display_driver.cpp`) using ESP-IDF `spi_master`.
- Adafruit GFX 1.12.6 provides drawing primitives for RoboEyes.
- I2S uses ESP-IDF `driver/i2s_std.h` with separate RX (mic) and TX (speaker)
  channels.
- NVS namespace `buddy` stores Wi-Fi, API key, and base URL.
- No LVGL, no Arduino_GFX library dependency.
