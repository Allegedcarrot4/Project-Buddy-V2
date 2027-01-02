"""Runtime configuration for the Project Buddy V2 voice proxy.

All values are overridable through environment variables so the same
image can be tuned for Fly.io (CPU) or any other Docker host without code
changes.
"""

from __future__ import annotations

import os
import tempfile
from pathlib import Path

from dotenv import load_dotenv


# Load the local, gitignored backend/.env file. Existing process variables
# take precedence, which keeps Fly secrets and PowerShell overrides effective.
load_dotenv(Path(__file__).with_name(".env"), override=False)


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
    # Default stays on Whisper large-v3-turbo as required for the project.
    # CPU deployments (e.g. Fly.io) should override STT_MODEL_ID with a
    # smaller model (fly.toml does this); the model id is purely env-driven.
    STT_MODEL_ID: str = _env("STT_MODEL_ID", "openai/whisper-large-v3-turbo")
    TTS_MODEL_ID: str = _env("TTS_MODEL_ID", "hexgrad/Kokoro-82M")

    # --- Compute ------------------------------------------------------------
    # "auto" -> CUDA when available, otherwise CPU. Also accepts "cpu",
    # "cuda", "cuda:0".
    DEVICE: str = _env("DEVICE", "auto")

    # Load models in a background thread at startup so the first voice
    # request does not pay the load/download cost.
    PRELOAD_MODELS: bool = _env_bool("PRELOAD_MODELS", False)

    # --- Audio --------------------------------------------------------------
    # Whisper expects 16 kHz mono. The ESP32-S3 + INMP441 typically streams
    # 16 kHz mono PCM already; we still normalize anything we receive.
    TARGET_SAMPLE_RATE: int = _env_int("TARGET_SAMPLE_RATE", 16000)
    # Kokoro-82M synthesizes at 24 kHz mono PCM — perfect for the
    # MAX98357A over I2S with no on-device codec decoding.
    TTS_SAMPLE_RATE: int = _env_int("TTS_SAMPLE_RATE", 24000)

    # A companion robot speaks in short utterances. Cap input to bound
    # Whisper compute and request duration.
    MAX_INPUT_SECONDS: float = _env_float("MAX_INPUT_SECONDS", 30.0)

    # Silence trimming (energy based, top_db relative to peak frame energy).
    SILENCE_TOP_DB: float = _env_float("SILENCE_TOP_DB", 40.0)
    SILENCE_FRAME_MS: float = _env_float("SILENCE_FRAME_MS", 20.0)
    SILENCE_MIN_SILENCE_MS: float = _env_float("SILENCE_MIN_SILENCE_MS", 250.0)

    # --- TTS voice -----------------------------------------------------------
    # Kokoro-82M voices (e.g. af_bella, af_sarah, am_adam, af_heart).
    TTS_VOICE: str = _env("TTS_VOICE", "af_bella")
    TTS_SPEED: float = _env_float("TTS_SPEED", 1.0)
    TTS_LANG_CODE: str = _env("TTS_LANG_CODE", "a")  # 'a' = American English

    # --- NVIDIA NIM conversational model ----------------------------------
    # The key is only used by the backend; never send it to the ESP32.
    NVIDIA_API_KEY: str | None = (
        _env("NVIDIA_API_KEY", _env("NIM_API_KEY", "")) or None
    )
    NIM_MODEL_ID: str = _env(
        "NIM_MODEL_ID", "nvidia/nemotron-3.5-lightning-30b-a3b"
    )
    NIM_TIMEOUT_SECONDS: float = _env_float("NIM_TIMEOUT_SECONDS", 45.0)
    NIM_MAX_TOKENS: int = _env_int("NIM_MAX_TOKENS", 128)

    # Maximum upload body bytes (multipart WAV). 30 s of 16-bit mono at
    # 16 kHz is ~960 kB; allow headroom for WAV headers/multipart overhead.
    MAX_UPLOAD_BYTES: int = _env_int("MAX_UPLOAD_BYTES", 2_000_000)
    # Whisper chunk length (seconds). Keeps each forward pass bounded.
    WHISPER_CHUNK_SECONDS: int = _env_int("WHISPER_CHUNK_SECONDS", 30)

    # --- Ephemeral storage --------------------------------------------------
    TMP_DIR: Path = Path(
        _env("TMP_DIR", str(Path(tempfile.gettempdir()) / "project-buddy-v2"))
    )
    # Synthesized WAV files are cached on disk for the client to download.
    # They are deleted after AUDIO_TTL_SECONDS or when more than
    # MAX_CACHED_AUDIO_FILES exist (oldest first).
    AUDIO_TTL_SECONDS: int = _env_int("AUDIO_TTL_SECONDS", 3600)
    MAX_CACHED_AUDIO_FILES: int = _env_int("MAX_CACHED_AUDIO_FILES", 200)

    # --- Optional lightweight auth ------------------------------------------
    # If API_KEY (or legacy SPACE_API_KEY) is set, every /v1 request must
    # supply X-API-Key: <value>. / and /health stay public for health checks.
    API_KEY: str | None = (
        _env("API_KEY", _env("SPACE_API_KEY", "")) or None
    )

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
