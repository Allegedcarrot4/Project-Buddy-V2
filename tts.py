"""Text-to-speech via hexgrad/Kokoro-82M. Emits 24 kHz mono PCM."""

from __future__ import annotations

from typing import Optional, Tuple

import numpy as np

from errors import VoiceError, CODE_TTS_FAILED, CODE_MODEL_LOAD_FAILED


class KokoroTTS:
    """Lazy, singleton Kokoro TTS. Loads once per GPU lease."""

    def __init__(
        self,
        model_id: str,
        voice: str = "af_bella",
        speed: float = 1.0,
        sample_rate: int = 24000,
    ) -> None:
        self._model_id = model_id
        self._voice = voice
        self._speed = speed
        self._sample_rate = sample_rate
        self._model: Optional[object] = None
        self._pipeline: Optional[object] = None
        self._loaded = False
        self._load_error: Optional[str] = None

    @property
    def loaded(self) -> bool:
        return self._loaded

    def load(self) -> None:
        if self._loaded or self._load_error is not None:
            return
        try:
            from kokoro import KModel, KPipeline  # hexgrad/Kokoro-82M

            model = KModel().cuda().eval()
            pipeline = KPipeline(lang_code="a")
            self._model = model
            self._pipeline = pipeline
            self._loaded = True
        except Exception as exc:  # noqa: BLE001
            self._load_error = str(exc)
            raise VoiceError(
                "error",
                CODE_MODEL_LOAD_FAILED,
                f"Failed to load Kokoro model {self._model_id}: {exc}",
            ) from exc

    def synthesize(
        self,
        text: str,
        voice: Optional[str] = None,
        speed: Optional[float] = None,
    ) -> Tuple[np.ndarray, int]:
        if not self._loaded:
            self.load()
        assert self._pipeline is not None

        voice = voice if voice is not None else self._voice
        speed = speed if speed is not None else self._speed

        try:
            chunks = []
            for _gs, _ps, audio in self._pipeline(
                text,
                voice=voice,
                speed=speed,
                split_pattern=r"\n+",
            ):
                if audio is None:
                    continue
                if hasattr(audio, "detach"):
                    audio = audio.detach().cpu().numpy()
                audio = np.asarray(audio, dtype=np.float32).reshape(-1)
                if audio.size:
                    chunks.append(audio)
        except TypeError as exc:
            # Kokoro API version mismatch — surface a clear, actionable error.
            raise VoiceError(
                "error",
                CODE_TTS_FAILED,
                f"Kokoro API call failed (check kokoro package version): {exc}",
            ) from exc
        except Exception as exc:  # noqa: BLE001
            raise VoiceError(
                "error",
                CODE_TTS_FAILED,
                f"Kokoro synthesis failed: {exc}",
            ) from exc

        if not chunks:
            raise VoiceError(
                "error",
                CODE_TTS_FAILED,
                "Kokoro produced no audio for the given text",
            )

        audio = np.concatenate(chunks).astype(np.float32)

        # Soft-clip protection so the MAX98357A never receives clipped PCM.
        peak = float(np.max(np.abs(audio))) if audio.size else 0.0
        if peak > 0.0:
            audio = audio * (0.90 / peak)

        return audio, self._sample_rate


__all__ = ["KokoroTTS"]
