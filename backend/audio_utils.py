"""WAV PCM I/O and silence trimming (stdlib only; no codec decode needed).

The ESP32-S3 sends mono PCM/WAV and plays back mono PCM/WAV, so this module
produces and consumes plain 16-bit PCM WAV containers with no compressed
payloads. The device needs zero on-device audio decoding.
"""

from __future__ import annotations

import io
import wave
from pathlib import Path
from typing import Tuple

import numpy as np

from errors import (
    VoiceError,
    CODE_INVALID_AUDIO,
    CODE_UNSUPPORTED_FORMAT,
)


def read_wav(path: Path | str | io.BytesIO) -> Tuple[np.ndarray, int]:
    """Read a mono PCM WAV file.

    Accepts a filesystem path or an open ``io.BytesIO`` (or similar)
    file-like object carrying WAV bytes.

    Returns ``(samples_float32, sample_rate)`` with samples in ``[-1.0, 1.0]``.
    Stereo is downmixed to mono by averaging channels.
    """
    try:
        if isinstance(path, (str, Path)):
            with wave.open(str(path), "rb") as w:
                return _decode_wav(w)
        with wave.open(path, "rb") as w:
            return _decode_wav(w)
    except (wave.Error, EOFError, OSError, ValueError) as exc:
        raise VoiceError(
            "error",
            CODE_INVALID_AUDIO,
            f"Cannot read WAV file: {exc}",
            http_status=400,
        ) from exc


def _decode_wav(w) -> Tuple[np.ndarray, int]:
    n_channels = w.getnchannels()
    sampwidth = w.getsampwidth()
    sr = w.getframerate()
    n_frames = w.getnframes()
    raw = w.readframes(n_frames)

    if sampwidth == 2:
        samples = np.frombuffer(raw, dtype="<i2").astype(np.float32) / 32768.0
    elif sampwidth == 1:
        samples = (np.frombuffer(raw, dtype=np.uint8).astype(np.float32) - 128.0) / 128.0
    elif sampwidth == 4:
        samples = np.frombuffer(raw, dtype="<i4").astype(np.float32) / 2147483648.0
    else:
        raise VoiceError(
            "error",
            CODE_UNSUPPORTED_FORMAT,
            f"Unsupported WAV sample width: {sampwidth} bytes",
            http_status=415,
        )

    if n_channels > 1:
        samples = samples.reshape(-1, n_channels).mean(axis=1)
    return samples, sr


def duration(samples: np.ndarray, sr: int) -> float:
    if sr <= 0:
        return 0.0
    return float(len(samples)) / float(sr)


def trim_silence(
    samples: np.ndarray,
    sr: int,
    top_db: float = 40.0,
    frame_ms: float = 20.0,
    min_silence_ms: float = 250.0,
) -> np.ndarray:
    """Energy-based leading/trailing silence trim.

    Returns the voiced slice of ``samples``. Empty if nothing above threshold.
    This avoids sending silence to Whisper, saving ZeroGPU compute.
    """
    if len(samples) == 0:
        return samples[:0]

    frame = max(1, int(sr * frame_ms / 1000.0))
    if frame > len(samples):
        frame = len(samples)

    # Frame RMS energy.
    n_frames = (len(samples) - frame) // frame + 1
    energy = np.empty(n_frames, dtype=np.float32)
    for i in range(n_frames):
        seg = samples[i * frame:(i + 1) * frame]
        energy[i] = float(np.sqrt(np.mean(seg * seg)))

    if energy.size == 0:
        return samples[:0]

    peak = float(energy.max())
    if peak <= 0.0:
        return samples[:0]

    threshold = peak * (10.0 ** (-top_db / 20.0))
    above = np.where(energy > threshold)[0]
    if above.size == 0:
        return samples[:0]

    start_frame = int(above[0])
    end_frame = int(above[-1])
    pad = max(1, int(sr * min_silence_ms / 1000.0))

    start = max(0, start_frame * frame - pad)
    end = min(len(samples), (end_frame + 1) * frame + pad)
    return samples[start:end]


def _write_wav_fileobj(fileobj, samples: np.ndarray, sr: int) -> None:
    samples = np.clip(samples, -1.0, 1.0)
    pcm = (samples * 32767.0).astype("<i2")
    with wave.open(fileobj, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(int(sr))
        w.writeframes(pcm.tobytes())


def write_wav(path: Path | str, samples: np.ndarray, sr: int) -> None:
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "wb") as f:
        _write_wav_fileobj(f, samples, sr)


def wav_bytes(samples: np.ndarray, sr: int) -> bytes:
    """Return PCM_16 mono WAV bytes (no external decode needed on ESP32)."""
    buf = io.BytesIO()
    _write_wav_fileobj(buf, samples, sr)
    return buf.getvalue()


__all__ = [
    "read_wav",
    "duration",
    "trim_silence",
    "write_wav",
    "wav_bytes",
]
