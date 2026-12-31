"""Structured error / state model for the voice proxy.

Every failure is mapped to a stable ``state`` that the ESP32 proxy and the
LVGL face UI can render deterministically:

  * success   - the turn completed
  * thinking  - accepted and being processed (transient, used while waiting)
  * error     - a recoverable processing failure; the client may retry
  * retry     - a transient infrastructure failure (service waking up,
                compute busy); the client should retry after
                ``retry_after`` seconds
  * quota_reached - the service quota / usage limit is exhausted; the UI
                should show a quota-reached screen and stop retrying
  * unavailable - the service is temporarily down; retry later

Each state carries a machine-readable ``code`` and an HTTP status code so the
client can decide what to do without parsing human text.
"""

from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime, timezone
from typing import Optional
import uuid


# ---------------------------------------------------------------------------
# States
# ---------------------------------------------------------------------------
STATE_SUCCESS = "success"
STATE_THINKING = "thinking"
STATE_ERROR = "error"
STATE_RETRY = "retry"
STATE_QUOTA_REACHED = "quota_reached"
STATE_UNAVAILABLE = "unavailable"

STATES = {
    STATE_SUCCESS,
    STATE_THINKING,
    STATE_ERROR,
    STATE_RETRY,
    STATE_QUOTA_REACHED,
    STATE_UNAVAILABLE,
}

# ---------------------------------------------------------------------------
# Machine-readable codes
# ---------------------------------------------------------------------------
CODE_OK = "ok"
CODE_INVALID_AUDIO = "invalid_audio"
CODE_UNSUPPORTED_FORMAT = "unsupported_format"
CODE_AUDIO_TOO_LONG = "audio_too_long"
CODE_NO_SPEECH = "no_speech"
CODE_EMPTY_TEXT = "empty_text"
CODE_TEXT_TOO_LONG = "text_too_long"
CODE_INVALID_VOICE = "invalid_voice"
CODE_STT_FAILED = "stt_failed"
CODE_TTS_FAILED = "tts_failed"
CODE_MODEL_LOAD_FAILED = "model_load_failed"
CODE_GPU_UNAVAILABLE = "gpu_unavailable"
CODE_GPU_QUOTA_EXCEEDED = "gpu_quota_exceeded"
CODE_COLD_START_TIMEOUT = "cold_start_timeout"
CODE_AUTH_REQUIRED = "auth_required"
CODE_RATE_LIMITED = "rate_limited"
CODE_AUDIO_NOT_FOUND = "audio_not_found"
CODE_INVALID_REQUEST = "invalid_request"
CODE_NOT_FOUND = "not_found"
CODE_METHOD_NOT_ALLOWED = "method_not_allowed"
CODE_INTERNAL = "internal_error"

# ---------------------------------------------------------------------------
# HTTP status mapping per state
# ---------------------------------------------------------------------------
STATE_HTTP_STATUS = {
    STATE_SUCCESS: 200,
    STATE_THINKING: 202,
    STATE_ERROR: 500,
    STATE_RETRY: 503,
    STATE_QUOTA_REACHED: 429,
    STATE_UNAVAILABLE: 503,
}


@dataclass
class VoiceError(Exception):
    """Raised internally to signal a structured failure."""

    state: str
    code: str
    message: str
    http_status: int = 500
    retry_after: Optional[int] = None
    request_id: Optional[str] = None

    def __post_init__(self) -> None:
        if self.state not in STATES:
            raise ValueError(f"unknown state: {self.state}")
        if self.http_status == 500 and self.state in STATE_HTTP_STATUS:
            self.http_status = STATE_HTTP_STATUS[self.state]

    def to_dict(self, include_timestamp: bool = True) -> dict:
        body: dict = {
            "state": self.state,
            "code": self.code,
            "message": self.message,
        }
        if self.request_id:
            body["request_id"] = self.request_id
        if self.retry_after is not None:
            body["retry_after"] = int(self.retry_after)
        if include_timestamp:
            body["timestamp"] = datetime.now(timezone.utc).isoformat()
        return body

    def http_response(self, request_id: Optional[str] = None):
        """Build a FastAPI ``JSONResponse`` carrying this error."""
        from fastapi.responses import JSONResponse

        rid = request_id or self.request_id or uuid.uuid4().hex
        body = self.to_dict()
        body["request_id"] = rid
        return JSONResponse(
            status_code=self.http_status,
            content=body,
            headers={"X-Request-Id": rid},
        )


def new_request_id() -> str:
    return uuid.uuid4().hex


def make_error(
    state: str,
    code: str,
    message: str,
    http_status: Optional[int] = None,
    retry_after: Optional[int] = None,
    request_id: Optional[str] = None,
) -> VoiceError:
    if http_status is None:
        http_status = STATE_HTTP_STATUS.get(state, 500)
    return VoiceError(
        state=state,
        code=code,
        message=message,
        http_status=http_status,
        retry_after=retry_after,
        request_id=request_id,
    )


def quota_error(retry_after: Optional[int] = None,
                request_id: Optional[str] = None) -> VoiceError:
    return make_error(
        STATE_QUOTA_REACHED,
        CODE_GPU_QUOTA_EXCEEDED,
        "The speech service usage quota has been reached. "
        "Retry after the quota resets, or stop retrying.",
        retry_after=retry_after,
        request_id=request_id,
    )


def retry_error(message: str, retry_after: int = 5,
                request_id: Optional[str] = None) -> VoiceError:
    return make_error(
        STATE_RETRY,
        CODE_GPU_UNAVAILABLE,
        message,
        retry_after=retry_after,
        request_id=request_id,
    )


def classify_exception(exc: BaseException,
                       request_id: Optional[str] = None) -> VoiceError:
    """Convert an arbitrary exception into a structured VoiceError.

    Quota exhaustion and transient compute-unavailability surface as runtime
    errors whose text we inspect. Anything unexpected becomes a generic
    ``error`` so the client still receives a stable, machine-readable shape.
    """
    text = " ".join(str(exc).split()).lower()
    if any(tok in text for tok in (
        "quota",
        "quota exceeded",
        "daily limit",
        "rate limit",
    )):
        return quota_error(retry_after=86400, request_id=request_id)
    if any(tok in text for tok in (
        "cold start",
        "timeout",
        "gpu busy",
        "unavailable",
        "no gpu",
        "cuda out of memory",
    )):
        return retry_error(
            message=str(exc) or "Speech service temporarily unavailable",
            retry_after=8,
            request_id=request_id,
        )
    if any(tok in text for tok in ("model", "load", "download", "checkpoint")):
        return make_error(
            STATE_ERROR,
            CODE_MODEL_LOAD_FAILED,
            f"Failed to load/download speech model: {exc}",
            request_id=request_id,
        )
    return make_error(
        STATE_ERROR,
        CODE_INTERNAL,
        f"Unexpected processing failure: {exc}",
        request_id=request_id,
    )


__all__ = [
    "STATE_SUCCESS",
    "STATE_THINKING",
    "STATE_ERROR",
    "STATE_RETRY",
    "STATE_QUOTA_REACHED",
    "STATE_UNAVAILABLE",
    "STATES",
    "CODE_OK",
    "CODE_INVALID_AUDIO",
    "CODE_UNSUPPORTED_FORMAT",
    "CODE_AUDIO_TOO_LONG",
    "CODE_NO_SPEECH",
    "CODE_EMPTY_TEXT",
    "CODE_TEXT_TOO_LONG",
    "CODE_INVALID_VOICE",
    "CODE_STT_FAILED",
    "CODE_TTS_FAILED",
    "CODE_MODEL_LOAD_FAILED",
    "CODE_GPU_UNAVAILABLE",
    "CODE_GPU_QUOTA_EXCEEDED",
    "CODE_COLD_START_TIMEOUT",
    "CODE_AUTH_REQUIRED",
    "CODE_RATE_LIMITED",
    "CODE_AUDIO_NOT_FOUND",
    "CODE_INVALID_REQUEST",
    "CODE_NOT_FOUND",
    "CODE_METHOD_NOT_ALLOWED",
    "CODE_INTERNAL",
    "STATE_HTTP_STATUS",
    "VoiceError",
    "make_error",
    "quota_error",
    "retry_error",
    "classify_exception",
    "new_request_id",
]
