"""Project Buddy V2 — voice proxy backend (FastAPI, CPU/CUDA).

English-only voice proxy for an ESP32-S3 companion robot
(Waveshare ESP32-S3-Touch-LCD-1.47, INMP441 mic, MAX98357A amp).

Endpoints:
  GET  /                        service info (public)
  GET  /health                  liveness/readiness for Fly.io (public)
  GET  /v1/metrics              model/device state for ops
  POST /v1/transcribe           mono PCM/WAV in -> English text
  POST /v1/synthesize           English text in -> mono PCM/WAV (Kokoro-82M)
  POST /v1/ai-voice-turn        full turn: WAV in -> transcript + AI reply + audio
  GET  /v1/audio/{name}         raw mono PCM/WAV bytes (audio/wav)

Models are loaded lazily once and reused for the lifetime of the process
(set PRELOAD_MODELS=1 to warm them in the background at startup).
"""

from __future__ import annotations

import hmac
import logging
import re
import threading
import time
from contextlib import asynccontextmanager
from datetime import datetime, timezone
from pathlib import Path
from typing import Optional

import torch
from fastapi import FastAPI, File, Request, UploadFile
from fastapi.exceptions import RequestValidationError
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import FileResponse, JSONResponse
from pydantic import BaseModel
from scalar_fastapi import AgentScalarConfig, add_scalar_reference
from starlette.exceptions import HTTPException as StarletteHTTPException

from audio_utils import duration, read_wav, trim_silence, write_wav
from config import API_KEY_HEADER, API_PREFIX, REQUEST_ID_HEADER, SETTINGS
from errors import (
    CODE_AUDIO_NOT_FOUND,
    CODE_AUDIO_TOO_LONG,
    CODE_AUTH_REQUIRED,
    CODE_EMPTY_TEXT,
    CODE_INVALID_REQUEST,
    CODE_INVALID_VOICE,
    CODE_METHOD_NOT_ALLOWED,
    CODE_NO_SPEECH,
    CODE_NOT_FOUND,
    CODE_TEXT_TOO_LONG,
    CODE_TTS_FAILED,
    STATE_ERROR,
    STATE_SUCCESS,
    VoiceError,
    classify_exception,
    make_error,
    new_request_id,
)
from nim_client import generate_reply as _nim_generate_reply
from stt import WhisperSTT
from tts import KokoroTTS

SERVICE_NAME = "project-buddy-v2"
SERVICE_VERSION = "2.0.0"
MAX_TEXT_CHARS = 400
SPEED_MIN = 0.5
SPEED_MAX = 2.0
AUDIO_NAME_RE = re.compile(r"^[0-9a-f]{32}_tts\.wav$")
VOICE_NAME_RE = re.compile(r"^[A-Za-z0-9_-]{1,40}$")

logger = logging.getLogger("project_buddy")
logging.basicConfig(
    level=getattr(logging, SETTINGS.LOG_LEVEL.upper(), logging.INFO),
    format="%(asctime)s %(levelname)s %(name)s: %(message)s",
)

# ---------------------------------------------------------------------------
# Global singletons (loaded lazily once, reused across requests)
# ---------------------------------------------------------------------------
_stt: Optional[WhisperSTT] = None
_tts: Optional[KokoroTTS] = None
_stt_lock = threading.Lock()
_tts_lock = threading.Lock()
_audio_lock = threading.Lock()

_started_at = datetime.now(timezone.utc)
_last_error: Optional[dict] = None

TMP_DIR: Path = SETTINGS.TMP_DIR
TMP_DIR.mkdir(parents=True, exist_ok=True)


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _now_iso() -> str:
    return datetime.now(timezone.utc).isoformat()


def _record_error(state: str, code: str, message: str) -> None:
    global _last_error
    _last_error = {
        "state": state,
        "code": code,
        "message": message,
        "at": _now_iso(),
    }


def _json_response(
    content: dict,
    status_code: int = 200,
    request_id: Optional[str] = None,
) -> JSONResponse:
    headers = {REQUEST_ID_HEADER: request_id} if request_id else None
    return JSONResponse(
        status_code=status_code,
        content=content,
        headers=headers,
    )


def _as_voice_error(exc: BaseException, request_id: str) -> VoiceError:
    if isinstance(exc, VoiceError):
        if not exc.request_id:
            exc.request_id = request_id
        return exc
    return classify_exception(exc, request_id=request_id)


def _error_response(exc: BaseException, request_id: str) -> JSONResponse:
    ve = _as_voice_error(exc, request_id)
    _record_error(ve.state, ve.code, ve.message)
    logger.warning(
        "request %s failed: state=%s code=%s message=%s",
        request_id, ve.state, ve.code, ve.message,
    )
    return ve.http_response(request_id)


def _safe_unlink(path: Path) -> None:
    try:
        path.unlink()
    except OSError:
        pass


def _cleanup_request_files(request_id: str) -> None:
    """Remove per-request input files; TTS output stays cached for download."""
    _safe_unlink(TMP_DIR / f"{request_id}_in.wav")
    _safe_unlink(TMP_DIR / f"{request_id}_trim.wav")


def _prune_audio_cache(protect: Optional[str] = None) -> None:
    """Enforce TTL and max-count limits on cached TTS WAV files."""
    now = time.time()
    ttl = SETTINGS.AUDIO_TTL_SECONDS
    max_files = max(1, int(SETTINGS.MAX_CACHED_AUDIO_FILES))
    with _audio_lock:
        entries: list[tuple[float, Path]] = []
        for path in TMP_DIR.glob("*_tts.wav"):
            try:
                mtime = path.stat().st_mtime
            except OSError:
                continue
            if ttl > 0 and now - mtime > ttl:
                _safe_unlink(path)
            else:
                entries.append((mtime, path))

        # Input/trim files are normally removed in a finally block; sweep
        # any leftovers from crashed requests once they are older than TTL.
        for pattern in ("*_in.wav", "*_trim.wav"):
            for path in TMP_DIR.glob(pattern):
                try:
                    if ttl > 0 and now - path.stat().st_mtime > ttl:
                        _safe_unlink(path)
                except OSError:
                    pass

        if len(entries) > max_files:
            # Oldest first; never evict the file this request just produced.
            entries.sort(key=lambda item: (item[1].name == protect, item[0]))
            for _mtime, path in entries[: len(entries) - max_files]:
                if path.name != protect:
                    _safe_unlink(path)


def _check_upload_size(request: Request, request_id: str) -> Optional[JSONResponse]:
    """Reject oversized uploads before they are read into memory."""
    length = request.headers.get("content-length")
    if length is None:
        return None
    try:
        size = int(length)
    except (TypeError, ValueError):
        return None
    if size > SETTINGS.MAX_UPLOAD_BYTES:
        return make_error(
            STATE_ERROR,
            CODE_AUDIO_TOO_LONG,
            f"Upload is {size} bytes; maximum {SETTINGS.MAX_UPLOAD_BYTES} "
            f"bytes ({SETTINGS.MAX_INPUT_SECONDS:g}s of mono PCM).",
            http_status=413,
            request_id=request_id,
        ).http_response(request_id)
    return None


def _save_upload(upload: UploadFile, request_id: str) -> Path:
    dest = TMP_DIR / f"{request_id}_in.wav"
    limit = SETTINGS.MAX_UPLOAD_BYTES
    total = 0
    with dest.open("wb") as out:
        while True:
            chunk = upload.file.read(65536)
            if not chunk:
                break
            total += len(chunk)
            if total > limit:
                raise make_error(
                    STATE_ERROR,
                    CODE_AUDIO_TOO_LONG,
                    f"Upload exceeds the {limit} byte limit "
                    f"({SETTINGS.MAX_INPUT_SECONDS:g}s of mono PCM).",
                    http_status=413,
                    request_id=request_id,
                )
            out.write(chunk)
    return dest


def _audio_url(request: Request, name: str) -> str:
    """Absolute, externally reachable audio URL (honours proxy headers)."""
    proto = request.headers.get("x-forwarded-proto", "").split(",")[0].strip()
    if proto not in ("http", "https"):
        proto = request.url.scheme
    host = (
        request.headers.get("x-forwarded-host")
        or request.headers.get("host")
        or request.url.netloc
    )
    host = host.split(",")[0].strip()
    return f"{proto}://{host}{API_PREFIX}/audio/{name}"


def _active_device() -> str:
    if SETTINGS.DEVICE != "auto":
        return SETTINGS.DEVICE
    return "cuda" if torch.cuda.is_available() else "cpu"


def _count_files(pattern: str) -> int:
    return sum(1 for _ in TMP_DIR.glob(pattern))


# ---------------------------------------------------------------------------
# Model wrappers (lazy load once, reused)
# ---------------------------------------------------------------------------

def _get_stt() -> WhisperSTT:
    global _stt
    if _stt is None or not _stt.loaded:
        instance = WhisperSTT(
            model_id=SETTINGS.STT_MODEL_ID,
            chunk_seconds=SETTINGS.WHISPER_CHUNK_SECONDS,
            device=SETTINGS.DEVICE,
        )
        instance.load()
        _stt = instance
    return _stt


def _transcribe(wav_path: str) -> str:
    with _stt_lock:
        return _get_stt().transcribe(wav_path)


def _get_tts() -> KokoroTTS:
    global _tts
    if _tts is None or not _tts.loaded:
        instance = KokoroTTS(
            model_id=SETTINGS.TTS_MODEL_ID,
            voice=SETTINGS.TTS_VOICE,
            speed=SETTINGS.TTS_SPEED,
            sample_rate=SETTINGS.TTS_SAMPLE_RATE,
            lang_code=SETTINGS.TTS_LANG_CODE,
            device=SETTINGS.DEVICE,
        )
        instance.load()
        _tts = instance
    return _tts


def _synthesize(text: str, voice: str, speed: float):
    with _tts_lock:
        return _get_tts().synthesize(text, voice=voice, speed=speed)


def _preload_models() -> None:
    for name, lock, loader in (
        ("stt", _stt_lock, _get_stt),
        ("tts", _tts_lock, _get_tts),
    ):
        started = time.perf_counter()
        try:
            with lock:
                loader()
            logger.info(
                "Preloaded %s model in %.1fs", name,
                time.perf_counter() - started,
            )
        except Exception as exc:  # noqa: BLE001
            ve = _as_voice_error(exc, new_request_id())
            _record_error(ve.state, ve.code, ve.message)
            logger.warning("Failed to preload %s model: %s", name, ve.message)


@asynccontextmanager
async def _lifespan(_app: FastAPI):
    TMP_DIR.mkdir(parents=True, exist_ok=True)
    _prune_audio_cache()
    if SETTINGS.PRELOAD_MODELS:
        threading.Thread(
            target=_preload_models, name="model-preload", daemon=True,
        ).start()
    yield


# ---------------------------------------------------------------------------
# FastAPI app
# ---------------------------------------------------------------------------
app = FastAPI(
    title="Project Buddy V2 — Voice Proxy",
    version=SERVICE_VERSION,
    lifespan=_lifespan,
    docs_url=None,
    redoc_url=None,
)
add_scalar_reference(
    app,
    route="/docs",
    agent=AgentScalarConfig(disabled=True),
    telemetry=False,
)


@app.middleware("http")
async def _api_key_middleware(request: Request, call_next):
    """Require ``X-API-Key`` on ``/v1/*`` when ``API_KEY`` is configured.

    Runs before routing, body parsing and validation, so unauthenticated
    callers cannot probe schemas or trigger any processing. ``/`` and
    ``/health`` stay public for Fly.io health checks. Registered before
    CORS so CORS wraps this middleware and adds headers to 401 responses.
    """
    configured = SETTINGS.API_KEY
    path = request.url.path
    is_api = path == API_PREFIX or path.startswith(API_PREFIX + "/")
    if configured is not None and is_api:
        supplied = request.headers.get(API_KEY_HEADER)
        # Compare bytes: compare_digest rejects non-ASCII str values, which
        # would otherwise turn a malformed header into a 500.
        valid = supplied is not None and hmac.compare_digest(
            supplied.encode("utf-8", "replace"), configured.encode("utf-8")
        )
        if not valid:
            rid = new_request_id()
            return make_error(
                STATE_ERROR,
                CODE_AUTH_REQUIRED,
                f"Missing or invalid {API_KEY_HEADER} header.",
                http_status=401,
                request_id=rid,
            ).http_response(rid)
    return await call_next(request)


app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_credentials=False,
    allow_methods=["*"],
    allow_headers=["*"],
)


# ---------------------------------------------------------------------------
# Structured error handlers (validation, 404/405, unexpected crashes)
# ---------------------------------------------------------------------------

@app.exception_handler(RequestValidationError)
async def _validation_exception_handler(
    _request: Request, exc: RequestValidationError,
):
    rid = new_request_id()
    details = exc.errors()
    first = details[0] if details else {}
    loc = ".".join(
        str(part) for part in first.get("loc", ())
        if part not in ("body", "query", "path", "header")
    )
    msg = str(first.get("msg", "Invalid request"))
    message = f"Invalid request: {loc + ': ' if loc else ''}{msg}"
    ve = make_error(
        STATE_ERROR,
        CODE_INVALID_REQUEST,
        message,
        http_status=422,
        request_id=rid,
    )
    _record_error(ve.state, ve.code, ve.message)
    return ve.http_response()


@app.exception_handler(StarletteHTTPException)
async def _http_exception_handler(
    _request: Request, exc: StarletteHTTPException,
):
    rid = new_request_id()
    if exc.status_code == 404:
        code, message = CODE_NOT_FOUND, "Endpoint not found."
    elif exc.status_code == 405:
        code, message = CODE_METHOD_NOT_ALLOWED, "Method not allowed."
    else:
        code = CODE_INVALID_REQUEST
        message = str(exc.detail or "Request failed.")
    ve = make_error(
        STATE_ERROR,
        code,
        message,
        http_status=exc.status_code,
        request_id=rid,
    )
    _record_error(ve.state, ve.code, ve.message)
    return ve.http_response()


@app.exception_handler(Exception)
async def _unhandled_exception_handler(request: Request, exc: Exception):
    rid = new_request_id()
    ve = classify_exception(exc, request_id=rid)
    _record_error(ve.state, ve.code, ve.message)
    logger.exception(
        "request %s unhandled %s: %s", rid, request.url.path, ve.message,
    )
    return ve.http_response()


class SynthesizeRequest(BaseModel):
    text: str
    voice: Optional[str] = None
    speed: Optional[float] = None


class AIVoiceTurnResponse(BaseModel):
    """Documented response for transcription, AI text, and generated audio."""

    state: str
    code: str
    transcription: str
    text: str
    audio_url: Optional[str]
    sample_rate: Optional[int]
    duration_s: Optional[float] = None
    stt_ms: Optional[float] = None
    llm_ms: Optional[float] = None
    tts_ms: Optional[float] = None
    request_id: str
    timestamp: str
    message: Optional[str] = None


# ---------------------------------------------------------------------------
# Endpoints
# ---------------------------------------------------------------------------

@app.get("/")
def root():
    return _json_response(
        {
            "service": SERVICE_NAME,
            "version": SERVICE_VERSION,
            "state": STATE_SUCCESS,
            "code": "ok",
            "health": "/health",
            "docs": "/docs",
            "ai_provider": "NVIDIA NIM",
            "ai_model": SETTINGS.NIM_MODEL_ID,
            "ai_enabled": SETTINGS.NVIDIA_API_KEY is not None,
            "endpoints": [
                f"POST {API_PREFIX}/transcribe",
                f"POST {API_PREFIX}/synthesize",
                f"POST {API_PREFIX}/ai-voice-turn",
                f"GET {API_PREFIX}/audio/{{name}}",
                f"GET {API_PREFIX}/metrics",
                "GET /health",
            ],
        }
    )


@app.get("/health")
def health():
    """Public liveness/readiness probe (no auth) for Fly.io checks."""
    return _json_response(
        {
            "state": STATE_SUCCESS,
            "code": "ok",
            "status": "healthy",
            "service": SERVICE_NAME,
            "version": SERVICE_VERSION,
            "device": _active_device(),
            "gpu_available": bool(torch.cuda.is_available()),
            "stt_loaded": _stt is not None and _stt.loaded,
            "tts_loaded": _tts is not None and _tts.loaded,
            "stt_model": SETTINGS.STT_MODEL_ID,
            "tts_model": SETTINGS.TTS_MODEL_ID,
            "nim_enabled": SETTINGS.NVIDIA_API_KEY is not None,
            "nim_model": SETTINGS.NIM_MODEL_ID,
            "uptime_seconds": int(
                (datetime.now(timezone.utc) - _started_at).total_seconds()
            ),
            "last_error": _last_error,
            "timestamp": _now_iso(),
        }
    )


@app.get(f"{API_PREFIX}/metrics")
def metrics(request: Request):
    return _json_response(
        {
            "state": STATE_SUCCESS,
            "code": "ok",
            "service": SERVICE_NAME,
            "version": SERVICE_VERSION,
            "stt_model": SETTINGS.STT_MODEL_ID,
            "tts_model": SETTINGS.TTS_MODEL_ID,
            "nim_enabled": SETTINGS.NVIDIA_API_KEY is not None,
            "nim_model": SETTINGS.NIM_MODEL_ID,
            "device": _active_device(),
            "gpu_available": bool(torch.cuda.is_available()),
            "preload_models": SETTINGS.PRELOAD_MODELS,
            "stt_loaded": _stt is not None and _stt.loaded,
            "tts_loaded": _tts is not None and _tts.loaded,
            "max_input_seconds": SETTINGS.MAX_INPUT_SECONDS,
            "max_upload_bytes": SETTINGS.MAX_UPLOAD_BYTES,
            "tts_sample_rate": SETTINGS.TTS_SAMPLE_RATE,
            "audio_ttl_seconds": SETTINGS.AUDIO_TTL_SECONDS,
            "max_cached_audio_files": SETTINGS.MAX_CACHED_AUDIO_FILES,
            "cached_audio_files": _count_files("*_tts.wav"),
            "temp_input_files": (
                _count_files("*_in.wav") + _count_files("*_trim.wav")
            ),
            "last_error": _last_error,
            "timestamp": _now_iso(),
        }
    )


@app.post(f"{API_PREFIX}/transcribe")
def transcribe(request: Request, file: UploadFile = File(...)):
    request_id = new_request_id()
    size_error = _check_upload_size(request, request_id)
    if size_error is not None:
        return size_error

    try:
        _save_upload(file, request_id)

        samples, sr = read_wav(TMP_DIR / f"{request_id}_in.wav")
        dur = duration(samples, sr)
        if dur > SETTINGS.MAX_INPUT_SECONDS:
            return make_error(
                STATE_ERROR,
                CODE_AUDIO_TOO_LONG,
                f"Audio is {dur:.1f}s; maximum "
                f"{SETTINGS.MAX_INPUT_SECONDS:g}s. Segment into shorter "
                "utterances.",
                http_status=413,
                request_id=request_id,
            ).http_response(request_id)

        trimmed = trim_silence(
            samples,
            sr,
            top_db=SETTINGS.SILENCE_TOP_DB,
            frame_ms=SETTINGS.SILENCE_FRAME_MS,
            min_silence_ms=SETTINGS.SILENCE_MIN_SILENCE_MS,
        )
        if len(trimmed) == 0:
            return make_error(
                STATE_ERROR,
                CODE_NO_SPEECH,
                "No speech detected after silence trimming.",
                http_status=422,
                request_id=request_id,
            ).http_response(request_id)

        trim_path = TMP_DIR / f"{request_id}_trim.wav"
        write_wav(trim_path, trimmed, sr)

        text = _transcribe(str(trim_path))
        if not text:
            return make_error(
                STATE_ERROR,
                CODE_NO_SPEECH,
                "Transcription returned empty text.",
                http_status=422,
                request_id=request_id,
            ).http_response(request_id)

        return _json_response(
            {
                "state": STATE_SUCCESS,
                "code": "ok",
                "text": text,
                "sample_rate": sr,
                "duration_s": round(dur, 3),
                "trimmed_duration_s": round(duration(trimmed, sr), 3),
                "request_id": request_id,
                "timestamp": _now_iso(),
            },
            request_id=request_id,
        )
    except Exception as exc:  # noqa: BLE001
        return _error_response(exc, request_id)
    finally:
        _cleanup_request_files(request_id)


@app.post(f"{API_PREFIX}/synthesize")
def synthesize(request: Request, payload: SynthesizeRequest):
    """Synthesize English text to mono PCM/WAV.

    Returns JSON with an ``audio_url``; the ESP32 GETs that URL for raw
    ``audio/wav`` bytes to play on the MAX98357A (no on-device decode).
    """
    request_id = new_request_id()
    text = payload.text or ""
    if not text.strip():
        return make_error(
            STATE_ERROR,
            CODE_EMPTY_TEXT,
            "Field 'text' is required and must be non-empty.",
            http_status=400,
            request_id=request_id,
        ).http_response(request_id)

    if len(text) > MAX_TEXT_CHARS:
        return make_error(
            STATE_ERROR,
            CODE_TEXT_TOO_LONG,
            f"Text is {len(text)} chars; maximum {MAX_TEXT_CHARS} for short "
            "spoken replies.",
            http_status=413,
            request_id=request_id,
        ).http_response(request_id)

    voice = (payload.voice or "").strip() or SETTINGS.TTS_VOICE
    if not VOICE_NAME_RE.fullmatch(voice):
        return make_error(
            STATE_ERROR,
            CODE_INVALID_VOICE,
            "Field 'voice' must be a Kokoro voice name such as 'af_bella'.",
            http_status=400,
            request_id=request_id,
        ).http_response(request_id)

    try:
        speed = float(payload.speed) if payload.speed is not None else SETTINGS.TTS_SPEED
    except (TypeError, ValueError):
        speed = SETTINGS.TTS_SPEED
    speed = min(max(speed, SPEED_MIN), SPEED_MAX)

    try:
        audio, sample_rate = _synthesize(text, voice, speed)
        out_path = TMP_DIR / f"{request_id}_tts.wav"
        write_wav(out_path, audio, sample_rate)
        _prune_audio_cache(protect=out_path.name)

        return _json_response(
            {
                "state": STATE_SUCCESS,
                "code": "ok",
                "audio_url": _audio_url(request, out_path.name),
                "sample_rate": sample_rate,
                "duration_s": round(duration(audio, sample_rate), 3),
                "text": text.strip(),
                "voice": voice,
                "speed": speed,
                "request_id": request_id,
                "timestamp": _now_iso(),
            },
            request_id=request_id,
        )
    except Exception as exc:  # noqa: BLE001
        return _error_response(exc, request_id)


@app.post(
    f"{API_PREFIX}/ai-voice-turn",
    response_model=AIVoiceTurnResponse,
    response_description=(
        "Whisper transcript, NVIDIA NIM assistant response, and Kokoro audio URL."
    ),
)
@app.post(f"{API_PREFIX}/voice-turn", include_in_schema=False)
def ai_voice_turn(request: Request, file: UploadFile = File(...)):
    """Transcribe a user's WAV, generate an AI response, and synthesize it.

    With NVIDIA NIM configured, ``transcription`` contains the recognized
    user speech and ``text`` contains the assistant's AI response. The
    ``audio_url`` serves that response as mono WAV for ESP32 playback.
    Without a NIM key, ``text`` echoes ``transcription``. The old
    ``/v1/voice-turn`` path remains as a hidden compatibility alias.
    """
    request_id = new_request_id()
    size_error = _check_upload_size(request, request_id)
    if size_error is not None:
        return size_error

    stt_ms = 0.0
    llm_ms = 0.0
    tts_ms = 0.0
    text = ""

    try:
        _save_upload(file, request_id)

        samples, sr = read_wav(TMP_DIR / f"{request_id}_in.wav")
        dur = duration(samples, sr)
        if dur > SETTINGS.MAX_INPUT_SECONDS:
            return make_error(
                STATE_ERROR,
                CODE_AUDIO_TOO_LONG,
                f"Audio is {dur:.1f}s; maximum "
                f"{SETTINGS.MAX_INPUT_SECONDS:g}s.",
                http_status=413,
                request_id=request_id,
            ).http_response(request_id)

        trimmed = trim_silence(
            samples,
            sr,
            top_db=SETTINGS.SILENCE_TOP_DB,
            frame_ms=SETTINGS.SILENCE_FRAME_MS,
            min_silence_ms=SETTINGS.SILENCE_MIN_SILENCE_MS,
        )
        if len(trimmed) == 0:
            return make_error(
                STATE_ERROR,
                CODE_NO_SPEECH,
                "No speech detected after silence trimming.",
                http_status=422,
                request_id=request_id,
            ).http_response(request_id)

        trim_path = TMP_DIR / f"{request_id}_trim.wav"
        write_wav(trim_path, trimmed, sr)

        # --- STT ---
        t0 = time.perf_counter()
        text = _transcribe(str(trim_path))
        stt_ms = (time.perf_counter() - t0) * 1000.0

        if not text:
            return make_error(
                STATE_ERROR,
                CODE_NO_SPEECH,
                "Transcription returned empty text.",
                http_status=422,
                request_id=request_id,
            ).http_response(request_id)

        # Without a configured NIM key, preserve the original transcript-echo
        # behavior. Once NVIDIA_API_KEY is set, NIM supplies the spoken reply.
        reply_text = text
        if SETTINGS.NVIDIA_API_KEY:
            t1 = time.perf_counter()
            reply_text = _nim_generate_reply(
                text,
                api_key=SETTINGS.NVIDIA_API_KEY,
                model=SETTINGS.NIM_MODEL_ID,
                timeout_seconds=SETTINGS.NIM_TIMEOUT_SECONDS,
                max_tokens=SETTINGS.NIM_MAX_TOKENS,
            )
            llm_ms = (time.perf_counter() - t1) * 1000.0
            if len(reply_text) > MAX_TEXT_CHARS:
                clipped = reply_text[:MAX_TEXT_CHARS - 3].rsplit(" ", 1)[0]
                reply_text = (clipped or reply_text[:MAX_TEXT_CHARS - 3]) + "..."

        # --- TTS ---
        t1 = time.perf_counter()
        try:
            audio, sample_rate = _synthesize(
                reply_text,
                voice=SETTINGS.TTS_VOICE,
                speed=SETTINGS.TTS_SPEED,
            )
        except Exception as exc:  # noqa: BLE001
            # STT succeeded; return the text but mark audio as failed.
            tts_ms = (time.perf_counter() - t1) * 1000.0
            ve = _as_voice_error(exc, request_id)
            _record_error(ve.state, ve.code, ve.message)
            logger.warning(
                "request %s TTS failed after STT: %s", request_id, ve.message,
            )
            return _json_response(
                {
                    "state": STATE_ERROR,
                    "code": CODE_TTS_FAILED,
                    "message": (
                        "Speech synthesis failed; text is still available."
                    ),
                    "text": reply_text,
                    "transcription": text,
                    "audio_url": None,
                    "sample_rate": None,
                    "stt_ms": round(stt_ms, 1),
                    "llm_ms": round(llm_ms, 1),
                    "tts_ms": round(tts_ms, 1),
                    "request_id": request_id,
                    "timestamp": _now_iso(),
                },
                request_id=request_id,
            )
        tts_ms = (time.perf_counter() - t1) * 1000.0

        tts_path = TMP_DIR / f"{request_id}_tts.wav"
        write_wav(tts_path, audio, sample_rate)
        _prune_audio_cache(protect=tts_path.name)

        return _json_response(
            {
                "state": STATE_SUCCESS,
                "code": "ok",
                "text": reply_text,
                "transcription": text,
                "audio_url": _audio_url(request, tts_path.name),
                "sample_rate": sample_rate,
                "duration_s": round(duration(audio, sample_rate), 3),
                "stt_ms": round(stt_ms, 1),
                "llm_ms": round(llm_ms, 1),
                "tts_ms": round(tts_ms, 1),
                "request_id": request_id,
                "timestamp": _now_iso(),
            },
            request_id=request_id,
        )
    except Exception as exc:  # noqa: BLE001
        return _error_response(exc, request_id)
    finally:
        _cleanup_request_files(request_id)


@app.get(f"{API_PREFIX}/audio/{{name}}")
def audio(request: Request, name: str):
    rid = new_request_id()
    if not AUDIO_NAME_RE.fullmatch(name):
        return make_error(
            STATE_ERROR,
            CODE_AUDIO_NOT_FOUND,
            "Audio not found.",
            http_status=404,
            request_id=rid,
        ).http_response()

    _prune_audio_cache()
    path = TMP_DIR / name
    if not path.is_file():
        return make_error(
            STATE_ERROR,
            CODE_AUDIO_NOT_FOUND,
            "Audio not found or expired.",
            http_status=404,
            request_id=rid,
        ).http_response()

    return FileResponse(
        path,
        media_type="audio/wav",
        filename=name,
        headers={"Cache-Control": "no-store"},
    )


__all__ = ["app"]
