# Project Buddy V2

Companion robot project built around an ESP32-S3 board
(Waveshare ESP32-S3-Touch-LCD-1.47, INMP441 microphone, MAX98357A amplifier)
and a Fly.io-hosted voice proxy.

## Repository layout

| Folder | What lives here | Status |
|--------|-----------------|--------|
| [`backend/`](backend/) | FastAPI voice service: Whisper STT + NVIDIA NIM conversational model + Kokoro-82M TTS (24 kHz mono WAV), deployed on Fly.io at https://project-buddy-v2.fly.dev | Running |
| [`firmware/`](firmware/) | ESP32-S3 board firmware: RoboEyes face UI on LCD, INMP441 mic capture, MAX98357A speaker playback, Wi-Fi/HTTPS voice client | Implemented — see [`firmware/README.md`](firmware/README.md) |

Each folder has its own README with details. `backend/` is self-contained:
its `Dockerfile`, `fly.toml`, dependencies and tests live there, so run its
commands from that folder.

## Backend (voice proxy)

```bash
cd backend
python tests/test_voice_proxy.py
```

See [`backend/README.md`](backend/README.md) for the API, environment
variables, Fly.io deployment and model notes.

## Firmware (board + face)

Built with PlatformIO (Arduino framework).  See [`firmware/README.md`](firmware/README.md) for build, flash, provisioning, and usage instructions.

```bash
cd firmware
pio run               # build
pio run --target upload  # flash
pio device monitor    # serial console (115200 baud)
```
