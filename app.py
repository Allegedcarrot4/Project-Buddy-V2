"""Project Buddy V2 — HF Spaces voice proxy backend.

English-only voice proxy for an ESP32-S3 companion robot
(Waveshare ESP32-S3-Touch-LCD-1.47, INMP441 mic, MAX98357A amp).

Endpoints (all under /v1):
  POST /v1/transcribe   mono PCM/WAV in  -> English text (Whisper large-v3-turbo)
  POST /v1/synthesize   English text in  -> mono PCM/WAV (Kokoro-82M, 24 kHz)
  POST /v1/voice-turn   full turn: WAV in -> {text, audio_url, state}
  GET  /v1/audio/{name} raw WAV bytes (audio/wav)
  GET  /health          service status
  GET  /v1/metrics      model/GPU state for ops

ZeroGPU: GPU-bound inference is wrapped in @spaces.GPU so Hugging Face
allocates, queues, and releases the GPU automatically. Models are loaded
lazily once per GPU lease and reused across turns within that lease.
"""

from __future__ import annotations

import shutil
import time
from datetime import datetime, timezone
from pathlib import Path
from threading import Lock
from typing import Optional

import gradio as gr
import numpy as np
import spaces
import torch
from fastapi import FastAPI, File, Request, UploadFile
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import FileResponse, JSONResponse, PlainTextResponse
from pydantic import BaseModel

from config import (
    API_KEY_HEADER,
    API_PREFIX,
    REQUEST_ID_HEADER,
    SETTINGS,
)
from audio_utils import (
    duration,
    read_wav,
    trim_silence,
    write_wav,
)
from errors import (
    STATE_ERROR,
    STATE_QUOTA_REACHED,
    STATE_RETRY,
    STATE_SUCCESS,
    STATE_UNAVAILABLE,
    CODE_AUDIO_TOO_LONG,
    CODE_AUTH_REQUIRED,
    CODE_EMPTY_TEXT,
    CODE_NO_SPEECH,
    CODE_TEXT_TOO_LONG,
    CODE_TTS_FAILED,
    VoiceError,
    classify_exception,
    make_error,
    new_request_id,
    quota_error,
)
from stt import WhisperSTT
from tts import KokoroTTS

# ---------------------------------------------------------------------------
# Global singletons (loaded lazily inside @spaces.GPU functions)
# ---------------------------------------------------------------------------
_stt: Optional[WhisperSTT] = None
_tts: Optional[KokoroTTS] = None
_stt_lock = Lock()
_tts_lock = Lock()

_started_at = datetime.now(timezone.utc)
_last_error: Optional[dict] = None

TMP_DIR = SETTINGS.TMP_DIR
TMP_DIR.mkdir(parents=True, exist_ok=True)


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


# ---------------------------------------------------------------------------
# GPU-bound inference (ZeroGPU manages allocation/queueing/duration)
# ---------------------------------------------------------------------------

@spaces.GPU(duration=SETTINGS.GPU_DURATION_SECONDS)
def _gpu_transcribe(wav_path: str) -> str:
    global _stt
    with _stt_lock:
        if _stt is None:
            _stt = WhisperSTT(
                model_id=SETTINGS.STT_MODEL_ID,
                chunk_seconds=SETTINGS.WHISPER_CHUNK_SECONDS,
            )
            _stt.load()
    return _stt.transcribe(wav_path)


@spaces.GPU(duration=SETTINGS.GPU_DURATION_SECONDS)
def _gpu_synthesize(text: str, voice: str, speed: float):
    global _tts
    with _tts_lock:
        if _tts is None:
            _tts = KokoroTTS(
                model_id=SETTINGS.TTS_MODEL_ID,
                voice=SETTINGS.TTS_VOICE,
                speed=SETTINGS.TTS_SPEED,
                sample_rate=SETTINGS.TTS_SAMPLE_RATE,
            )
            _tts.load()
    return _tts.synthesize(text, voice=voice, speed=speed)


# ---------------------------------------------------------------------------
# Gradio app + custom FastAPI routes (Gradio serves demo.app)
# ---------------------------------------------------------------------------

demo = gr.Blocks()
app: FastAPI = demo.app

app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_credentials=True,
    allow_methods=["*"],
    allow_headers=["*"],
)

# ---------------------------------------------------------------------------
# Request / response models
# ---------------------------------------------------------------------------

class SynthesizeRequest(BaseModel):
    text: str
    voice: Optional[str] = None
    speed: Optional[float] = None


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _check_api_key(request: Request) -> Optional[JSONResponse]:
    if SETTINGS.SPACE_API_KEY is None:
        return None
    if request.headers.get(API_KEY_HEADER) != SETTINGS.SPACE_API_KEY:
        return make_error(
            "error",
            CODE_AUTH_REQUIRED,
            "Missing or invalid X-API-Key",
            request_id=new_request_id(),
        ).http_response()


def _check_upload_size(request: Request) -> Optional[JSONResponse]:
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
            "error",
            CODE_AUDIO_TOO_LONG,
            f"Upload is {size} bytes; maximum {SETTINGS.MAX_UPLOAD_BYTES} bytes "
            f"({SETTINGS.MAX_INPUT_SECONDS}s of mono PCM).",
            http_status=413,
            request_id=new_request_id(),
        ).http_response()


def _cleanup_temp(prefix: str) -> None:
    """Best-effort removal of our ephemeral temp files in /tmp."""
    try:
        for p in TMP_DIR.glob(f"{prefix}*"):
            try:
                p.unlink()
            except OSError:
                pass
    except OSError:
        pass


def _save_upload(upload: UploadFile, request_id: str) -> Path:
    dest = TMP_DIR / f"{request_id}_in.wav"
    with dest.open("wb") as out:
        shutil.copyfileobj(upload.file, out)
    return dest


def _audio_url(request: Request, name: str) -> str:
    base = str(request.base_url).rstrip("/")
    return f"{base}{API_PREFIX}/audio/{name}"


# ---------------------------------------------------------------------------
# Endpoints
# ---------------------------------------------------------------------------

@app.get("/health")
def health(request: Request):
    auth = _check_api_key(request)
    if auth is not None:
        return auth
    # On ZeroGPU, CUDA is only visible inside a @spaces.GPU lease, so a
    # False reading here does not mean the service is down. Overall health
    # is keyed on the app responding; gpu_cuda is best-effort/ephemeral.
    gpu_ok = torch.cuda.is_available()
    return JSONResponse(
        status_code=200,
        content={
            "state": STATE_SUCCESS,
            "code": "ok",
            "status": "healthy",
            "gpu_cuda": bool(gpu_ok),
            "gpu_ephemeral": True,
            "stt_loaded": _stt is not None and _stt.loaded,
            "tts_loaded": _tts is not None and _tts.loaded,
            "uptime_seconds": int(
                (datetime.now(timezone.utc) - _started_at).total_seconds()
            ),
            "last_error": _last_error,
            "timestamp": _now_iso(),
        },
    )


@app.get(f"{API_PREFIX}/metrics")
def metrics(request: Request):
    auth = _check_api_key(request)
    if auth is not None:
        return auth
    return JSONResponse(
        status_code=200,
        content={
            "code": "ok",
            "stt_model": SETTINGS.STT_MODEL_ID,
            "tts_model": SETTINGS.TTS_MODEL_ID,
            "stt_loaded": _stt is not None and _stt.loaded,
            "tts_loaded": _tts is not None and _tts.loaded,
            "gpu_available": bool(torch.cuda.is_available()),
            "gpu_duration_seconds": SETTINGS.GPU_DURATION_SECONDS,
            "max_input_seconds": SETTINGS.MAX_INPUT_SECONDS,
            "tts_sample_rate": SETTINGS.TTS_SAMPLE_RATE,
            "temp_files": (
                len(list(TMP_DIR.glob("*_in.wav")))
                + len(list(TMP_DIR.glob("*_trim.wav")))
                + len(list(TMP_DIR.glob("*_tts.wav")))
            ),
            "last_error": _last_error,
            "timestamp": _now_iso(),
        },
    )


@app.post(f"{API_PREFIX}/transcribe")
def transcribe(request: Request, file: UploadFile = File(...)):
    request_id = new_request_id()
    auth = _check_api_key(request)
    if auth is not None:
        return auth

    size_limit = _check_upload_size(request)
    if size_limit is not None:
        return size_limit

    in_path: Optional[Path] = None
    trim_path: Optional[Path] = None
    try:
        in_path = _save_upload(file, request_id)

        samples, sr = read_wav(in_path)
        dur = duration(samples, sr)

        if dur > SETTINGS.MAX_INPUT_SECONDS:
            return make_error(
                "error",
                CODE_AUDIO_TOO_LONG,
                f"Audio is {dur:.1f}s; maximum "
                f"{SETTINGS.MAX_INPUT_SECONDS}s. Segment into shorter "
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
                "error",
                CODE_NO_SPEECH,
                "No speech detected after silence trimming.",
                request_id=request_id,
            ).http_response(request_id)

        trim_path = TMP_DIR / f"{request_id}_trim.wav"
        write_wav(trim_path, trimmed, sr)

        try:
            text = _gpu_transcribe(str(trim_path))
        except VoiceError:
            raise
        except Exception as exc:  # noqa: BLE001
            ve = classify_exception(exc, request_id=request_id)
            _record_error(ve.state, ve.code, ve.message)
            return ve.http_response(request_id)

        if not text:
            return make_error(
                "error",
                CODE_NO_SPEECH,
                "Transcription returned empty text.",
                request_id=request_id,
            ).http_response(request_id)

        return JSONResponse(
            status_code=200,
            content={
                "state": STATE_SUCCESS,
                "code": "ok",
                "text": text,
                "sample_rate": sr,
                "duration_s": round(dur, 3),
                "trimmed_duration_s": round(duration(trimmed, sr), 3),
                "request_id": request_id,
                "timestamp": _now_iso(),
            },
        )

    except VoiceError as ve:
        _record_error(ve.state, ve.code, ve.message)
        return ve.http_response(request_id)
    except Exception as exc:  # noqa: BLE001
        ve = classify_exception(exc, request_id=request_id)
        _record_error(ve.state, ve.code, ve.message)
        return ve.http_response(request_id)
    finally:
        _cleanup_temp(request_id)


@app.post(f"{API_PREFIX}/synthesize")
def synthesize(request: Request, payload: SynthesizeRequest):
    """Synthesize English text to mono PCM/WAV.

    Returns JSON with an ``audio_url``; the ESP32 GETs that URL for raw
    ``audio/wav`` bytes to play on the MAX98357A (no on-device decode).
    """
    request_id = new_request_id()
    auth = _check_api_key(request)
    if auth is not None:
        return auth

    text = payload.text or ""
    if not text.strip():
        return make_error(
            "error",
            CODE_EMPTY_TEXT,
            "Field 'text' is required and must be non-empty.",
            http_status=400,
            request_id=request_id,
        ).http_response(request_id)

    if len(text) > 400:
        return make_error(
            "error",
            CODE_TEXT_TOO_LONG,
            f"Text is {len(text)} chars; maximum 400 for short spoken "
            "replies.",
            http_status=413,
            request_id=request_id,
        ).http_response(request_id)

    voice = payload.voice or SETTINGS.TTS_VOICE
    speed = payload.speed if payload.speed is not None else SETTINGS.TTS_SPEED
    try:
        speed = float(speed)
    except (TypeError, ValueError):
        speed = SETTINGS.TTS_SPEED

    try:
        audio, sample_rate = _gpu_synthesize(text, voice, speed)
    except VoiceError:
        raise
    except Exception as exc:  # noqa: BLE001
        ve = classify_exception(exc, request_id=request_id)
        _record_error(ve.state, ve.code, ve.message)
        return ve.http_response(request_id)

    out_path = TMP_DIR / f"{request_id}_tts.wav"
    write_wav(out_path, audio, sample_rate)

    return JSONResponse(
        status_code=200,
        content={
            "state": STATE_SUCCESS,
            "code": "ok",
            "audio_url": _audio_url(request, out_path.name),
            "sample_rate": sample_rate,
            "duration_s": round(duration(audio, sample_rate), 3),
            "text": text.strip(),
            "voice": voice,
            "request_id": request_id,
            "timestamp": _now_iso(),
        },
    )


@app.post(f"{API_PREFIX}/voice-turn")
def voice_turn(request: Request, file: UploadFile = File(...)):
    """Full voice turn: transcribe WAV input, then synthesize a spoken reply.

    Returns JSON with the transcribed text and an ``audio_url`` to fetch the
    raw mono PCM/WAV reply. The ESP32 GETs ``audio_url`` for playback on the
    MAX98357A (no on-device codec decode).
    """
    request_id = new_request_id()
    auth = _check_api_key(request)
    if auth is not None:
        return auth

    size_limit = _check_upload_size(request)
    if size_limit is not None:
        return size_limit

    in_path: Optional[Path] = None
    trim_path: Optional[Path] = None
    tts_path: Optional[Path] = None
    stt_ms = 0.0
    tts_ms = 0.0
    text = ""

    try:
        in_path = _save_upload(file, request_id)

        samples, sr = read_wav(in_path)
        dur = duration(samples, sr)

        if dur > SETTINGS.MAX_INPUT_SECONDS:
            return make_error(
                "error",
                CODE_AUDIO_TOO_LONG,
                f"Audio is {dur:.1f}s; maximum "
                f"{SETTINGS.MAX_INPUT_SECONDS}s.",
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
                "error",
                CODE_NO_SPEECH,
                "No speech detected after silence trimming.",
                request_id=request_id,
            ).http_response(request_id)

        trim_path = TMP_DIR / f"{request_id}_trim.wav"
        write_wav(trim_path, trimmed, sr)

        # --- STT ---
        t0 = time.perf_counter()
        try:
            text = _gpu_transcribe(str(trim_path))
        except VoiceError:
            raise
        except Exception as exc:  # noqa: BLE001
            ve = classify_exception(exc, request_id=request_id)
            _record_error(ve.state, ve.code, ve.message)
            return ve.http_response(request_id)
        stt_ms = (time.perf_counter() - t0) * 1000.0

        if not text:
            return make_error(
                "error",
                CODE_NO_SPEECH,
                "Transcription returned empty text.",
                request_id=request_id,
            ).http_response(request_id)

        # --- TTS ---
        body_voice = SETTINGS.TTS_VOICE
        body_speed = SETTINGS.TTS_SPEED

        t1 = time.perf_counter()
        try:
            audio, sample_rate = _gpu_synthesize(
                text,
                voice=body_voice,
                speed=body_speed,
            )
        except VoiceError:
            # STT succeeded; return text but mark audio as failed.
            tts_ms = (time.perf_counter() - t1) * 1000.0
            return JSONResponse(
                status_code=200,
                content={
                    "state": STATE_ERROR,
                    "code": CODE_TTS_FAILED,
                    "message": (
                        "Speech synthesis failed; text is still available."
                    ),
                    "text": text,
                    "audio_url": None,
                    "sample_rate": None,
                    "stt_ms": round(stt_ms, 1),
                    "tts_ms": round(tts_ms, 1),
                    "request_id": request_id,
                    "timestamp": _now_iso(),
                },
            )
        except Exception as exc:  # noqa: BLE001
            ve = classify_exception(exc, request_id=request_id)
            _record_error(ve.state, ve.code, ve.message)
            return ve.http_response(request_id)
        tts_ms = (time.perf_counter() - t1) * 1000.0

        tts_path = TMP_DIR / f"{request_id}_tts.wav"
        write_wav(tts_path, audio, sample_rate)

        return JSONResponse(
            status_code=200,
            content={
                "state": STATE_SUCCESS,
                "code": "ok",
                "text": text,
                "audio_url": _audio_url(request, tts_path.name),
                "sample_rate": sample_rate,
                "duration_s": round(duration(audio, sample_rate), 3),
                "stt_ms": round(stt_ms, 1),
                "tts_ms": round(tts_ms, 1),
                "request_id": request_id,
                "timestamp": _now_iso(),
            },
        )

    except VoiceError as ve:
        _record_error(ve.state, ve.code, ve.message)
        return ve.http_response(request_id)
    except Exception as exc:  # noqa: BLE001
        ve = classify_exception(exc, request_id=request_id)
        _record_error(ve.state, ve.code, ve.message)
        return ve.http_response(request_id)
    finally:
        _cleanup_temp(request_id)


@app.get(f"{API_PREFIX}/audio/{{name}}")
def audio(name: str):
    path = TMP_DIR / name
    if not path.exists():
        return PlainTextResponse(status_code=404, content="audio not found")
    return FileResponse(path, media_type="audio/wav")


# Minimal Gradio UI for manual smoke testing (not required by the ESP32 client).
with demo:
    gr.Markdown("## Project Buddy V2 — Voice Proxy")
    gr.Markdown(
        "English-only voice proxy for ESP32-S3 companion robot. "
        "Programmatic endpoints under ``/v1``:\n"
        "- POST /v1/transcribe\n"
        "- POST /v1/synthesize\n"
        "- POST /v1/voice-turn\n"
        "- GET /v1/audio/{name}\n"
        "- GET /health\n"
        "- GET /v1/metrics"
    )


__all__ = ["app", "demo"]
