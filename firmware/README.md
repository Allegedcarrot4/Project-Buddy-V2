# Firmware (ESP32-S3 board + face)

**Status: placeholder — not implemented yet.**

This folder will hold everything that runs on the robot board:

- **Face UI** — LVGL screens and animations driven by the backend's
  structured states (`success`, `thinking`, `error`, `retry`,
  `quota_reached`, `unavailable`) on the Waveshare
  ESP32-S3-Touch-LCD-1.47.
- **Audio** — INMP441 I²S microphone capture (mono WAV for `/v1/voice-turn`)
  and MAX98357A I²S playback of the 24 kHz mono WAV returned by the backend.
- **Networking** — Wi-Fi setup and HTTPS client for the voice proxy
  (`https://project-buddy-v2.fly.dev`), sending `X-API-Key` on `/v1/*`
  calls and downloading the `audio_url` reply.

Nothing is implemented here yet; this folder only reserves the location in
the repository. See [`../backend/README.md`](../backend/README.md) for the
backend API contract.
