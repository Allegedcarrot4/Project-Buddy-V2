"""Speech-to-text via openai/whisper-large-v3-turbo."""

from __future__ import annotations

from typing import Optional

import torch
from transformers import pipeline

from errors import VoiceError, CODE_STT_FAILED, CODE_MODEL_LOAD_FAILED


class WhisperSTT:
    """Lazy, singleton Whisper STT. Loads once per GPU lease."""

    def __init__(self, model_id: str, chunk_seconds: int = 30) -> None:
        self._model_id = model_id
        self._chunk_seconds = chunk_seconds
        self._pipe: Optional[object] = None
        self._loaded = False
        self._load_error: Optional[str] = None

    @property
    def loaded(self) -> bool:
        return self._loaded

    def load(self) -> None:
        if self._loaded or self._load_error is not None:
            return
        try:
            self._pipe = pipeline(
                "automatic-speech-recognition",
                model=self._model_id,
                torch_dtype=torch.float16,
                device=0,
            )
            self._loaded = True
        except Exception as exc:  # noqa: BLE001 - translate to structured error
            self._load_error = str(exc)
            raise VoiceError(
                "error",
                CODE_MODEL_LOAD_FAILED,
                f"Failed to load Whisper model {self._model_id}: {exc}",
            ) from exc

    def transcribe(self, wav_path: str) -> str:
        if not self._loaded:
            self.load()
        assert self._pipe is not None
        try:
            result = self._pipe(
                wav_path,
                chunk_length_s=self._chunk_seconds,
                return_timestamps=False,
            )
        except Exception as exc:  # noqa: BLE001
            raise VoiceError(
                "error",
                CODE_STT_FAILED,
                f"Whisper transcription failed: {exc}",
            ) from exc
        text = (result or {}).get("text", "") or ""
        return text.strip()


__all__ = ["WhisperSTT"]
