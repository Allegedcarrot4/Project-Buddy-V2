# Project Buddy V2 — Voice Proxy Backend

English-only voice proxy for an ESP32-S3 companion robot
(Waveshare ESP32-S3-Touch-LCD-1.47, INMP441 mic, MAX98357A amp).

Pure FastAPI service, deployed on **Fly.io** (CPU). Accepts mono PCM/WAV
speech, returns English text (Whisper) and uncompressed mono PCM/WAV speech
(Kokoro-82M, 24 kHz) so the robot needs no on-device codec decoding.

> **Monorepo note:** this is the `backend/` folder of Project Buddy V2
> (the board-side code will live in `../firmware/`). This folder is
> self-contained — run every command in this README (tests, `pip`, `fly`)
> from inside `backend/`.

## Models

| Task | Model | Notes |
|------|-------|-------|
| STT | `openai/whisper-large-v3-turbo` (default) | English-only (language forced to `en`). CPU hosts override via `STT_MODEL_ID` — `fly.toml` uses `openai/whisper-base.en` so Whisper and Kokoro fit together in 2 GB RAM. |
| TTS | `hexgrad/Kokoro-82M` | 24 kHz mono PCM WAV output. |

Model IDs are environment variables, so switching models needs no code
change (`fly secrets set STT_MODEL_ID=...` or edit `fly.toml`).

## Endpoints

| Method | Path | Description |
|--------|------|-------------|
| `GET` | `/` | Service info (public) |
| `GET` | `/health` | Liveness/readiness probe (public, used by Fly.io checks) |
| `GET` | `/v1/metrics` | Model/device/cache state for ops |
| `POST` | `/v1/transcribe` | Multipart `file` (mono PCM/WAV) → English text |
| `POST` | `/v1/synthesize` | JSON `{ text, voice?, speed? }` → `{ audio_url, ... }` |
| `POST` | `/v1/voice-turn` | Multipart `file` (WAV) → STT + TTS → `{ text, audio_url, stt_ms, tts_ms, ... }` |
| `GET` | `/v1/audio/{name}` | Raw mono PCM/WAV bytes (`audio/wav`) for playback |

`audio_url` returned by `/v1/synthesize` and `/v1/voice-turn` is absolute
and stays downloadable for `AUDIO_TTL_SECONDS` (default 1 hour). The ESP32
GETs it and streams the WAV bytes to the MAX98357A.

If `API_KEY` is configured, all `/v1/*` requests must send
`X-API-Key: <key>`. The key is checked in middleware before routing,
body parsing or validation, so unauthenticated requests always get
`401 auth_required` — even for unknown `/v1/*` paths, malformed JSON,
invalid fields or oversized uploads. `/` and `/health` remain public for
health checks. The key is compared in constant time.

### Example: voice turn

```bash
curl -X POST "$APP_URL/v1/voice-turn" \
  -H "X-API-Key: $API_KEY" \
  -F "file=@utterance_16k_mono.wav"
```

```json
{
  "state": "success",
  "code": "ok",
  "text": "What is the weather today?",
  "audio_url": "https://<app>.fly.dev/v1/audio/<id>_tts.wav",
  "sample_rate": 24000,
  "duration_s": 2.5,
  "stt_ms": 9472.2,
  "tts_ms": 4414.1,
  "request_id": "...",
  "timestamp": "..."
}
```

Measured on the Fly `shared-cpu-2x` / 2 GB Machine: a 2.5 s utterance
transcribes in ~9–14 s and synthesizes in ~4–5 s (warm voice turns ~15–19 s
total). After a Machine start, background preloading takes roughly 40 s
(Whisper ~10–15 s, Kokoro ~25–30 s) before `stt_loaded`/`tts_loaded` are
both true; the first STT request can take ~30 s while caches warm.

## Client → LVGL state mapping

Every response carries a machine `state` and `code`:

| State | Meaning | LVGL face action |
|-------|---------|------------------|
| `success` | Turn complete | Speaking/idle face, play audio |
| `thinking` | Accepted, processing | Listening/thinking face |
| `error` | Recoverable failure | Error face; client may retry |
| `retry` | Transient (service waking / busy) | Thinking face; retry after `retry_after` seconds |
| `quota_reached` | Usage quota exhausted | Quota screen; **stop retrying** |
| `unavailable` | Service down | Retry later |

Each error includes `state`, `code`, `message`, optional `retry_after`
(seconds), and `request_id` for client/server correlation.

## Behaviour

- **Lazy model loading**: models load on first use and are reused for the
  life of the process. `PRELOAD_MODELS=1` warms them in a background thread
  at startup so the first request is fast (the Fly config enables this).
- **Audio limits**: input capped at `MAX_INPUT_SECONDS` (30 s) and
  `MAX_UPLOAD_BYTES` (2 MB); energy-based silence trimming runs before STT.
- **Text limits**: `/v1/synthesize` caps text at 400 characters; `speed` is
  clamped to 0.5–2.0; `voice` must be a valid Kokoro voice name.
- **Audio cache hygiene**: TTS WAVs expire after `AUDIO_TTL_SECONDS` and
  the cache is capped at `MAX_CACHED_AUDIO_FILES` (oldest evicted first).
  Per-request input/trim files are deleted immediately after the request.
- **Structured errors**: invalid WAV → 400 `invalid_audio`; unsupported
  sample width → 415 `unsupported_format`; silence-only input → 422
  `no_speech`; oversized audio → 413 `audio_too_long`; missing/bad API key
  → 401 `auth_required`; expired/unknown audio name → 404 `audio_not_found`.
  FastAPI validation errors (missing `file`/`text`, bad JSON) return 422
  `invalid_request`; unknown endpoints return 404 `not_found`; wrong methods
  return 405 `method_not_allowed`. Every error response (and every success
  response) carries `request_id` in the body and the `X-Request-Id` header.

## Configuration (environment variables)

| Variable | Default | Purpose |
|----------|---------|---------|
| `STT_MODEL_ID` | `openai/whisper-large-v3-turbo` | Whisper model (`fly.toml` sets `openai/whisper-base.en` for CPU) |
| `TTS_MODEL_ID` | `hexgrad/Kokoro-82M` | Kokoro model |
| `DEVICE` | `auto` | `auto`, `cpu`, `cuda`, `cuda:0` |
| `PRELOAD_MODELS` | `0` | Warm models in a background thread at startup (`1` on Fly) |
| `TARGET_SAMPLE_RATE` | `16000` | Reference STT input rate |
| `TTS_SAMPLE_RATE` | `24000` | Kokoro output rate |
| `TTS_VOICE` | `af_bella` | Default Kokoro speaker |
| `TTS_SPEED` | `1.0` | Default Kokoro speed |
| `TTS_LANG_CODE` | `a` | Kokoro language (`a` = American English) |
| `MAX_INPUT_SECONDS` | `30` | Max input audio length |
| `MAX_UPLOAD_BYTES` | `2000000` | Max upload body size |
| `SILENCE_TOP_DB` | `40` | Silence trim threshold |
| `TMP_DIR` | `<temp>/project-buddy-v2` | Ephemeral WAV cache directory |
| `AUDIO_TTL_SECONDS` | `3600` | TTS WAV cache lifetime |
| `MAX_CACHED_AUDIO_FILES` | `200` | Max cached TTS WAVs |
| `API_KEY` | _(unset)_ | Optional `X-API-Key` auth for `/v1/*` (legacy `SPACE_API_KEY` also honored) |
| `LOG_LEVEL` | `INFO` | Log level |

## Deploy to Fly.io

Prerequisites: `flyctl` installed and signed in (`fly auth login`).
Run these commands from the `backend/` folder, because `fly.toml`,
`Dockerfile` and the Docker build context live here:

```bash
cd backend
fly launch --org arjun-patil --region iad --ha=false --no-deploy
fly deploy --ha=false
```

The live app is already deployed as `project-buddy-v2`; future deploys only
need `cd backend && fly deploy --ha=false`.

`fly.toml` configures:

- one `shared-cpu-2x` Machine with `2gb` RAM in `iad` (Ashburn, Virginia — closest active Fly region to Downingtown, PA; `ewr` is deprecated),
- HTTP service on internal port `8080`, health check `GET /health`,
- auto stop/start when idle (`min_machines_running = 0`),
- `STT_MODEL_ID=openai/whisper-base.en`, `PRELOAD_MODELS=1`.

The Docker image bakes in Whisper (`openai/whisper-base.en`), Kokoro-82M
weights, and spaCy's `en_core_web_sm` (used by Kokoro's English G2P) at
build time (`--build-arg PRELOAD_MODELS=0` skips the HF weight download), so
Machine restarts do not need to re-download anything. PyTorch is pinned to
`2.14.1` (CPU wheel) because `curated-transformers`, pulled in by
`misaki[en]`, imports `torch.jit.script` which torch 2.16 removed.

Both models stay resident for fast reuse, which sets the RAM floor: with a
2 GB Machine, `openai/whisper-small.en` (922 MB fp32 weights) plus Kokoro
was OOM-killed on the first transcription, while `whisper-base.en` (277 MB)
fits comfortably. For higher transcription accuracy give the Machine more
RAM and a larger model:

```bash
fly scale memory 4096 -a project-buddy-v2
fly secrets set STT_MODEL_ID=openai/whisper-small.en -a project-buddy-v2
# or STT_MODEL_ID=openai/whisper-large-v3-turbo (expect slower CPU latency)
```

Set optional secrets (never put them in `fly.toml`):

```bash
fly secrets set API_KEY=<random-key> -a <app-name>
```

### Smoke test

```bash
curl https://<app-name>.fly.dev/health
# When API_KEY is set, /v1/* requires the header (without it: 401 auth_required):
curl -H "X-API-Key: $API_KEY" https://<app-name>.fly.dev/v1/metrics
```

## Local development

```bash
pip install -r requirements.txt
uvicorn app:app --host 0.0.0.0 --port 8080
```

`deploy_to_hf.py` / `deploy_to_hf.ps1` and the Hugging Face frontmatter were
the earlier Hugging Face Spaces deployment path; they are not used on Fly.io.

## Tests

```bash
python tests/test_voice_proxy.py
```

37 offline unit/API tests cover config, structured errors, WAV handling and
silence trimming, endpoint validation/auth (including auth running before
validation/routing and non-ASCII key rejection), structured 404/405/422
envelopes, audio TTL/cache eviction, the TTS-output cleanup regression, and
CPU/CUDA model wrapper selection. They stub inference, so no models or GPU
are needed.

## Project layout

| File | Purpose |
|------|---------|
| `app.py` | FastAPI app, endpoints, model lifecycle, audio cache |
| `config.py` | Environment-driven settings |
| `stt.py` | Lazy Whisper STT wrapper (CPU/CUDA, English) |
| `tts.py` | Lazy Kokoro-82M TTS wrapper (CPU/CUDA) |
| `audio_utils.py` | WAV read/write (16-bit PCM mono) + silence trimming |
| `errors.py` | Structured states, codes, error classification |
| `Dockerfile` | CPU-only Fly.io image with baked models |
| `fly.toml` | Fly.io app configuration |
| `tests/test_voice_proxy.py` | Offline unit/API regression tests |
