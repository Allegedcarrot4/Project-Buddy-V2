"""Speech-to-text via Whisper (English-only).

Defaults to ``openai/whisper-large-v3-turbo`` as required for the project;
CPU hosts (Fly.io) override ``STT_MODEL_ID`` with a smaller model. For
multilingual Whisper checkpoints the language is forced to English.
"""

from __future__ import annotations

from typing import Optional

import torch
from transformers import pipeline

from errors import VoiceError, CODE_STT_FAILED, CODE_MODEL_LOAD_FAILED


class WhisperSTT:
    """Lazy, singleton Whisper STT loaded once and reused across requests."""

    def __init__(
        self,
        model_id: str,
        chunk_seconds: int = 30,
        device: str = "auto",
    ) -> None:
        self._model_id = model_id
        self._chunk_seconds = chunk_seconds
        self._requested_device = device
        self._device: Optional[str] = None
        self._pipe: Optional[object] = None
        self._loaded = False
        self._load_error: Optional[str] = None
        self._generate_kwargs: Optional[dict] = None

    @property
    def loaded(self) -> bool:
        return self._loaded

    @property
    def device(self) -> Optional[str]:
        return self._device

    def _resolve_device(self) -> str:
        if self._requested_device == "auto":
            return "cuda:0" if torch.cuda.is_available() else "cpu"
        return self._requested_device

    def load(self) -> None:
        if self._loaded:
            return
        try:
            device = self._resolve_device()
            if device.startswith("cuda") and not torch.cuda.is_available():
                device = "cpu"
            torch_dtype = (
                torch.float16 if device.startswith("cuda") else torch.float32
            )
            self._pipe = pipeline(
                "automatic-speech-recognition",
                model=self._model_id,
                torch_dtype=torch_dtype,
                device=device,
            )
            # English-only checkpoints (.en) do not accept a language hint;
            # multilingual checkpoints must be pinned to English.
            if self._model_id.lower().endswith(".en"):
                self._generate_kwargs = None
            else:
                self._generate_kwargs = {"language": "en", "task": "transcribe"}
            self._device = device
            self._loaded = True
            self._load_error = None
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
            kwargs: dict = {
                "chunk_length_s": self._chunk_seconds,
                "return_timestamps": False,
            }
            if self._generate_kwargs:
                kwargs["generate_kwargs"] = self._generate_kwargs
            result = self._pipe(wav_path, **kwargs)
        except Exception as exc:  # noqa: BLE001
            raise VoiceError(
                "error",
                CODE_STT_FAILED,
                f"Whisper transcription failed: {exc}",
            ) from exc
        if isinstance(result, list):
            text = " ".join(
                str((item or {}).get("text", "") or "") for item in result
            )
        else:
            text = (result or {}).get("text", "") or ""
        return " ".join(text.split())


__all__ = ["WhisperSTT"]
