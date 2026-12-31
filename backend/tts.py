"""Text-to-speech via hexgrad/Kokoro-82M. Emits 24 kHz mono PCM."""

from __future__ import annotations

from typing import Optional, Tuple

import numpy as np

from errors import VoiceError, CODE_TTS_FAILED, CODE_MODEL_LOAD_FAILED


class KokoroTTS:
    """Lazy, singleton Kokoro TTS loaded once and reused across requests."""

    def __init__(
        self,
        model_id: str,
        voice: str = "af_bella",
        speed: float = 1.0,
        sample_rate: int = 24000,
        lang_code: str = "a",
        device: str = "auto",
    ) -> None:
        self._model_id = model_id
        self._voice = voice
        self._speed = speed
        self._sample_rate = sample_rate
        self._lang_code = lang_code
        self._requested_device = device
        self._device: Optional[str] = None
        self._model: Optional[object] = None
        self._pipeline: Optional[object] = None
        self._loaded = False
        self._load_error: Optional[str] = None

    @property
    def loaded(self) -> bool:
        return self._loaded

    @property
    def device(self) -> Optional[str]:
        return self._device

    def load(self) -> None:
        if self._loaded:
            return
        try:
            import torch
            from kokoro import KModel, KPipeline  # hexgrad/Kokoro-82M

            device = self._requested_device
            if device == "auto":
                device = "cuda" if torch.cuda.is_available() else "cpu"
            elif device.startswith("cuda") and not torch.cuda.is_available():
                device = "cpu"

            model = KModel(repo_id=self._model_id).to(device).eval()
            pipeline = KPipeline(
                lang_code=self._lang_code,
                repo_id=self._model_id,
                model=model,
                device=device,
            )
            self._model = model
            self._pipeline = pipeline
            self._device = device
            self._loaded = True
            self._load_error = None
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
            for result in self._pipeline(
                text,
                voice=voice,
                speed=speed,
                split_pattern=r"\n+",
            ):
                # kokoro >= 0.9 yields KPipeline.Result with an `.audio`
                # attribute; older releases yield (gs, ps, audio) tuples.
                audio = getattr(result, "audio", None)
                if audio is None and isinstance(result, (tuple, list)) and len(result) >= 3:
                    audio = result[2]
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

        # Soft normalization so the MAX98357A never receives clipped PCM.
        peak = float(np.max(np.abs(audio))) if audio.size else 0.0
        if peak > 0.0:
            audio = audio * (0.90 / peak)

        return audio, self._sample_rate


__all__ = ["KokoroTTS"]
