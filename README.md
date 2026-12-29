---
title: Project Buddy V2 — Voice Proxy
emoji: 🤖
colorFrom: blue
colorTo: indigo
sdk: gradio
sdk_version: 5.0.0
app_file: app.py
pinned: false
---

# Project Buddy V2 — Voice Proxy Backend

English-only voice proxy for an ESP32-S3 companion robot
(Waveshare ESP32-S3-Touch-LCD-1.47, INMP441 mic, MAX98357A amp),
running on Hugging Face Spaces under the **$0 free tier** (ZeroGPU).

## Models

| Task | Model | Notes |
|------|-------|-------|
| STT | `openai/whisper-large-v3-turbo` | 16 kHz mono English input |
| TTS | `hexgrad/Kokoro-82M` | 24 kHz mono PCM WAV output |

## Endpoints (all under `/v1`)

### `POST /v1/transcribe`
Multipart `file` (mono PCM/WAV). Returns English text.

### `POST /v1/synthesize`
JSON `{ text, voice?, speed? }`. Returns `{ audio_url, ... }`.
GET `audio_url` for raw `audio/wav` bytes (no device-side decode).

### `POST /v1/voice-turn`
Multipart `file` (WAV) + optional JSON voice-turn params. Full turn:
STT → TTS. Returns `{ text, audio_url, state, stt_ms, tts_ms, ... }`.

### `GET /v1/audio/{name}`
Raw mono PCM/WAV bytes (`audio/wav`) for ESP32 playback.

### `GET /health`, `GET /v1/metrics`
Service status and model/GPU state.

## Client → LVGL state mapping

Every response carries a machine `state` and `code`:

| State | Meaning | LVGL face action |
|-------|---------|------------------|
| `success` | Turn complete | Speaking/idle face, play audio |
| `thinking` | Accepted, processing | Listening/thinking face |
| `error` | Recoverable failure | Error face; client may retry |
| `retry` | Transient (cold start / GPU busy) | Thinking face; retry after `retry_after` |
| `quota_reached` | Daily ZeroGPU GPU quota exhausted | Quota screen; **stop retrying** |
| `unavailable` | Service down | Retry later |

Each error includes `code`, `message`, `retry_after` (seconds), and
`request_id` for client/server correlation.

## ZeroGPU considerations

- Models are **lazy singletons**: loaded once per GPU lease, reused across
  turns within that lease.
- GPU is held warm (`GPU_DURATION_SECONDS`, default 300 s) between turns
  to avoid cold starts on back-to-back robot conversation.
- Input audio is capped at 30 s and energy-trimmed of silence before
  Whisper, bounding compute and queue time.
- Temp WAV files live in ephemeral `/tmp` with TTL cleanup.

## Configuration (environment variables)

| Variable | Default | Purpose |
|----------|---------|---------|
| `STT_MODEL_ID` | `openai/whisper-large-v3-turbo` | Whisper model |
| `TTS_MODEL_ID` | `hexgrad/Kokoro-82M` | Kokoro model |
| `TARGET_SAMPLE_RATE` | `16000` | STT input rate |
| `TTS_SAMPLE_RATE` | `24000` | TTS output rate |
| `MAX_INPUT_SECONDS` | `30` | Max input audio length |
| `SILENCE_TOP_DB` | `40` | Silence trim threshold |
| `TTS_VOICE` | `af_bella` | Kokoro speaker |
| `TTS_SPEED` | `1.0` | Kokoro speed |
| `GPU_DURATION_SECONDS` | `300` | GPU warm duration |
| `SPACE_API_KEY` | _(unset)_ | Optional `X-API-Key` auth |
| `LOG_LEVEL` | `INFO` | Log level |

## Deploy to HF Spaces

1. Create a new Space (SDK: Gradio, hardware: ZeroGPU / CPU basic).
2. Add these files to the Space repo.
3. Set `requirements.txt` as the Space's dependency file.
4. Configure secrets (`SPACE_API_KEY` if desired) in Space settings.
5. The Space entrypoint is `app.py` (Gradio `demo.app` exposes the FastAPI
   routes under `/v1`).
