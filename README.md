# Project Buddy V2

Companion robot project built around an ESP32-S3 board
(Waveshare ESP32-S3-Touch-LCD-1.47, INMP441 microphone, MAX98357A amplifier)
and a Fly.io-hosted voice proxy.

## Repository layout

| Folder | What lives here | Status |
|--------|-----------------|--------|
| [`backend/`](backend/) | Pure FastAPI voice proxy: English-only Whisper STT + Kokoro-82M TTS (24 kHz mono WAV), deployed on Fly.io at https://project-buddy-v2.fly.dev | Running |
| [`firmware/`](firmware/) | ESP32-S3 board firmware: LVGL face UI, microphone capture, speaker playback, Wi-Fi/API client | Placeholder — not implemented yet |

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

Not implemented yet — see [`firmware/README.md`](firmware/README.md) for the
planned scope.
