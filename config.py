"""Runtime configuration for the Project Buddy V2 voice proxy.

All values are overridable through environment variables so the same
image can be tuned for the HF Spaces free tier without code changes.
"""

from __future__ import annotations

import os
from pathlib import Path


def _env(name: str, default: str) -> str:
    return os.environ.get(name, default)


def _env_int(name: str, default: int) -> int:
    try:
        return int(os.environ.get(name, default))
    except (TypeError, ValueError):
        return default


def _env_float(name: str, default: float) -> float:
    try:
        return float(os.environ.get(name, default))
    except (TypeError, ValueError):
        return default


def _env_bool(name: str, default: bool) -> bool:
    return str(os.environ.get(name, str(int(default)))).lower() in {
        "1", "true", "yes", "on",
    }


class Settings:
    """Immutable-ish configuration namespace. Instantiate once at import."""

    # --- Hugging Face model identifiers -------------------------------------
    STT_MODEL_ID: str = _env("STT_MODEL_ID", "openai/whisper-large-v3-turbo")
    TTS_MODEL_ID: str = _env("TTS_MODEL_ID", "hexgrad/Kokoro-82M")

    # --- Audio --------------------------------------------------------------
    # Whisper expects 16 kHz mono. The ESP32-S3 + INMP441 typically streams
    # 16 kHz mono PCM already; we still normalize anything we receive.
    TARGET_SAMPLE_RATE: int = _env_int("TARGET_SAMPLE_RATE", 16000)
    # Kokoro-82M synthesizes at 24 kHz mono PCM — perfect for the
    # MAX98357A over I2S with no on-device codec decoding.
    TTS_SAMPLE_RATE: int = _env_int("TTS_SAMPLE_RATE", 24000)

    # A companion robot speaks in short utterances. Cap input to bound
    # Whisper compute and ZeroGPU queue time.
    MAX_INPUT_SECONDS: float = _env_float("MAX_INPUT_SECONDS", 30.0)

    # Silence trimming (energy based, top_db relative to peak frame energy).
    SILENCE_TOP_DB: float = _env_float("SILENCE_TOP_DB", 40.0)
    SILENCE_FRAME_MS: float = _env_float("SILENCE_FRAME_MS", 20.0)
    SILENCE_MIN_SILENCE_MS: float = _env_float("SILENCE_MIN_SILENCE_MS", 250.0)

    # --- TTS voice -----------------------------------------------------------
    # Kokoro-82M voices (e.g. af_bella, af_sarah, am_adam). Confirm against the
    # pinned hexgrad/Kokoro-82M revision; override here if a revision renames
    # the default speaker.
    TTS_VOICE: str = _env("TTS_VOICE", "af_bella")
    TTS_SPEED: float = _env_float("TTS_SPEED", 1.0)

    # --- ZeroGPU / infrastructure -------------------------------------------
    # Seconds to keep the GPU warm after an inference call so a back-to-back
    # robot conversation reuses the loaded models instead of cold-starting.
    GPU_DURATION_SECONDS: int = _env_int("GPU_DURATION_SECONDS", 300)

    # Maximum upload body bytes (multipart WAV). 30 s of 16-bit mono at
    # 16 kHz is ~960 kB; allow headroom for WAV headers/multipart overhead.
    MAX_UPLOAD_BYTES: int = _env_int("MAX_UPLOAD_BYTES", 2_000_000)
    # Whisper chunk length (seconds). Keeps each forward pass bounded.
    WHISPER_CHUNK_SECONDS: int = _env_int("WHISPER_CHUNK_SECONDS", 30)

    # --- Ephemeral storage --------------------------------------------------
    TMP_DIR: Path = Path(_env("TMP_DIR", "/tmp"))
    AUDIO_TTL_SECONDS: int = _env_int("AUDIO_TTL_SECONDS", 3600)
    MAX_CACHED_AUDIO_FILES: int = _env_int("MAX_CACHED_AUDIO_FILES", 200)

    # --- Optional lightweight auth ------------------------------------------
    # If SPACE_API_KEY is set, every request must supply X-API-Key: <value>.
    # Disabled by default because the ESP32 client is constrained.
    SPACE_API_KEY: str | None = _env("SPACE_API_KEY", None) or None

    # --- Logging ------------------------------------------------------------
    LOG_LEVEL: str = _env("LOG_LEVEL", "INFO")


SETTINGS = Settings()

# Request id header echoed back to the client for client/server correlation.
REQUEST_ID_HEADER: str = "X-Request-Id"

API_KEY_HEADER: str = "X-API-Key"

# Mount prefix for all versioned voice endpoints.
API_PREFIX: str = "/v1"


__all__ = [
    "SETTINGS",
    "REQUEST_ID_HEADER",
    "API_KEY_HEADER",
    "API_PREFIX",
]
