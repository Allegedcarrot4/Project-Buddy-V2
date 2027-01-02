"""Regression tests for Project Buddy V2 (Fly.io CPU FastAPI backend).

Run with:  python tests/test_voice_proxy.py
Uses stubbed STT/TTS inference and a temporary TMP_DIR; no models required.
"""

from __future__ import annotations

import io
import os
import sys
import tempfile
import time
import types
import unittest
import wave
from pathlib import Path
from unittest import mock

# --- Test environment must be set before importing app/config -------------
_TEST_TMP = Path(tempfile.mkdtemp(prefix="buddy_test_"))
os.environ["TMP_DIR"] = str(_TEST_TMP)
os.environ.pop("API_KEY", None)
os.environ.pop("SPACE_API_KEY", None)
os.environ["PRELOAD_MODELS"] = "0"

PROJECT_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PROJECT_DIR))

# Stub transformers so stt.py imports without the real package installed.
if "transformers" not in sys.modules:
    _tr = types.ModuleType("transformers")
    _tr.pipeline = lambda *a, **k: None  # type: ignore[attr-defined]
    sys.modules["transformers"] = _tr

import numpy as np  # noqa: E402
from fastapi.testclient import TestClient  # noqa: E402

import app as app_module  # noqa: E402
import audio_utils  # noqa: E402
import config  # noqa: E402
import errors  # noqa: E402


def make_wav(sr: int = 16000, seconds: float = 1.0, freq: float = 440.0,
             amplitude: float = 0.5, channels: int = 1,
             sampwidth: int = 2) -> bytes:
    n = int(sr * seconds)
    if freq <= 0:
        samples = np.zeros(n, dtype=np.float32)
    else:
        t = np.arange(n, dtype=np.float32) / sr
        samples = (amplitude * np.sin(2 * np.pi * freq * t)).astype(np.float32)
    if sampwidth == 2:
        pcm = (samples * 32767.0).astype("<i2")
    elif sampwidth == 1:
        pcm = ((samples + 1.0) * 127.5).astype(np.uint8)
    else:
        raise ValueError("unsupported in test helper")
    if channels > 1:
        pcm = np.repeat(pcm, channels)
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(sampwidth)
        w.setframerate(sr)
        w.writeframes(pcm.tobytes())
    return buf.getvalue()


class ConfigAndErrorsTests(unittest.TestCase):
    def test_default_stt_model_is_large_v3_turbo(self):
        self.assertEqual(
            config.Settings.STT_MODEL_ID, "openai/whisper-large-v3-turbo"
        )
        self.assertEqual(config.SETTINGS.TTS_MODEL_ID, "hexgrad/Kokoro-82M")

    def test_api_prefix_and_headers(self):
        self.assertEqual(config.API_PREFIX, "/v1")
        self.assertEqual(config.API_KEY_HEADER, "X-API-Key")
        self.assertEqual(config.REQUEST_ID_HEADER, "X-Request-Id")

    def test_error_http_mapping(self):
        self.assertEqual(errors.make_error("retry", "x", "m").http_status, 503)
        self.assertEqual(errors.make_error("quota_reached", "x", "m").http_status, 429)
        self.assertEqual(errors.make_error("error", "x", "m", http_status=400).http_status, 400)
        self.assertEqual(errors.make_error("success", "x", "m").http_status, 200)

    def test_quota_error_shape(self):
        ve = errors.quota_error(retry_after=86400, request_id="abc")
        body = ve.to_dict()
        self.assertEqual(body["state"], "quota_reached")
        self.assertEqual(body["code"], "gpu_quota_exceeded")
        self.assertEqual(body["retry_after"], 86400)
        self.assertEqual(body["request_id"], "abc")
        self.assertEqual(ve.http_status, 429)

    def test_classify_exception(self):
        self.assertEqual(
            errors.classify_exception(RuntimeError("daily quota reached")).state,
            "quota_reached",
        )
        self.assertEqual(
            errors.classify_exception(RuntimeError("GPU busy, try later")).state,
            "retry",
        )
        self.assertEqual(
            errors.classify_exception(RuntimeError("model download failed")).code,
            "model_load_failed",
        )
        self.assertEqual(
            errors.classify_exception(ValueError("weird")).code, "internal_error"
        )

    def test_request_id_unique(self):
        self.assertNotEqual(errors.new_request_id(), errors.new_request_id())
        self.assertEqual(len(errors.new_request_id()), 32)


class AudioUtilsTests(unittest.TestCase):
    def test_wav_bytes_roundtrip(self):
        samples = np.linspace(-0.5, 0.5, 1600, dtype=np.float32)
        data = audio_utils.wav_bytes(samples, 16000)
        decoded, sr = audio_utils.read_wav(io.BytesIO(data))
        self.assertEqual(sr, 16000)
        self.assertEqual(len(decoded), len(samples))
        self.assertAlmostEqual(float(decoded[100]), float(samples[100]), places=3)

    def test_read_wav_from_path_and_stereo_downmix(self):
        data = make_wav(sr=16000, seconds=0.25, channels=2)
        p = _TEST_TMP / "stereo.wav"
        p.write_bytes(data)
        samples, sr = audio_utils.read_wav(p)
        self.assertEqual(sr, 16000)
        self.assertEqual(len(samples), 4000)

    def test_invalid_and_unsupported(self):
        with self.assertRaises(errors.VoiceError) as cm:
            audio_utils.read_wav(io.BytesIO(b"not a wav"))
        self.assertEqual(cm.exception.code, "invalid_audio")
        self.assertEqual(cm.exception.http_status, 400)

        # 24-bit WAV -> unsupported sample width -> 415
        buf = io.BytesIO()
        with wave.open(buf, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(3)
            w.setframerate(16000)
            w.writeframes(b"\x00\x00\x00" * 100)
        with self.assertRaises(errors.VoiceError) as cm2:
            audio_utils.read_wav(io.BytesIO(buf.getvalue()))
        self.assertEqual(cm2.exception.code, "unsupported_format")
        self.assertEqual(cm2.exception.http_status, 415)

    def test_trim_silence(self):
        sr = 16000
        silence = np.zeros(int(sr * 0.5), dtype=np.float32)
        t = np.arange(int(sr * 0.5), dtype=np.float32) / sr
        tone = (0.4 * np.sin(2 * np.pi * 300 * t)).astype(np.float32)
        trimmed = audio_utils.trim_silence(
            np.concatenate([silence, tone, silence]), sr
        )
        self.assertGreater(len(trimmed), int(sr * 0.4))
        self.assertLessEqual(len(trimmed), len(tone) + int(sr * 0.6))
        self.assertEqual(len(audio_utils.trim_silence(silence, sr)), 0)


class AppEndpointTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.client = TestClient(app_module.app)

    def setUp(self):
        for p in _TEST_TMP.glob("*.wav"):
            p.unlink()
        app_module._last_error = None
        app_module.TMP_DIR = _TEST_TMP
        self._stt_patch = mock.patch.object(
            app_module, "_transcribe", return_value="hello robot"
        )
        self._tts_patch = mock.patch.object(
            app_module,
            "_synthesize",
            return_value=(np.full(2400, 0.25, dtype=np.float32), 24000),
        )
        self.stt_mock = self._stt_patch.start()
        self.tts_mock = self._tts_patch.start()
        self.addCleanup(self._stt_patch.stop)
        self.addCleanup(self._tts_patch.stop)
        self.api_key_patch = mock.patch.object(config.SETTINGS, "API_KEY", None)
        self.api_key_patch.start()
        self.addCleanup(self.api_key_patch.stop)

    # --- public endpoints ---------------------------------------------------
    def test_root_and_health_public(self):
        r = self.client.get("/")
        self.assertEqual(r.status_code, 200)
        self.assertEqual(r.json()["service"], "project-buddy-v2")
        r = self.client.get("/health")
        self.assertEqual(r.status_code, 200)
        body = r.json()
        self.assertEqual(body["state"], "success")
        self.assertEqual(body["status"], "healthy")
        self.assertIn("stt_model", body)

    def test_metrics(self):
        r = self.client.get("/v1/metrics")
        self.assertEqual(r.status_code, 200)
        body = r.json()
        self.assertEqual(body["stt_model"], config.SETTINGS.STT_MODEL_ID)
        self.assertEqual(body["tts_model"], "hexgrad/Kokoro-82M")
        self.assertIn("cached_audio_files", body)

    # --- transcribe -----------------------------------------------------------
    def test_transcribe_success_and_cleanup(self):
        wav = make_wav(seconds=1.0)
        r = self.client.post(
            "/v1/transcribe",
            files={"file": ("in.wav", wav, "audio/wav")},
        )
        self.assertEqual(r.status_code, 200, r.text)
        body = r.json()
        self.assertEqual(body["state"], "success")
        self.assertEqual(body["text"], "hello robot")
        self.assertEqual(body["request_id"], r.headers.get("X-Request-Id"))
        self.assertEqual(self.stt_mock.call_count, 1)
        # Input and trimmed temp files must be cleaned up.
        self.assertEqual(list(_TEST_TMP.glob("*_in.wav")), [])
        self.assertEqual(list(_TEST_TMP.glob("*_trim.wav")), [])

    def test_transcribe_invalid_audio(self):
        r = self.client.post(
            "/v1/transcribe",
            files={"file": ("in.wav", b"garbage", "audio/wav")},
        )
        self.assertEqual(r.status_code, 400)
        self.assertEqual(r.json()["code"], "invalid_audio")

    def test_transcribe_silence_only(self):
        wav = make_wav(seconds=1.0, freq=0)
        r = self.client.post(
            "/v1/transcribe",
            files={"file": ("in.wav", wav, "audio/wav")},
        )
        self.assertEqual(r.status_code, 422)
        self.assertEqual(r.json()["code"], "no_speech")

    def test_transcribe_too_long(self):
        wav = make_wav(seconds=2.0)
        with mock.patch.object(config.SETTINGS, "MAX_INPUT_SECONDS", 1.0):
            r = self.client.post(
                "/v1/transcribe",
                files={"file": ("in.wav", wav, "audio/wav")},
            )
        self.assertEqual(r.status_code, 413)
        self.assertEqual(r.json()["code"], "audio_too_long")

    def test_transcribe_upload_too_large(self):
        wav = make_wav(seconds=0.5)
        with mock.patch.object(config.SETTINGS, "MAX_UPLOAD_BYTES", 100):
            r = self.client.post(
                "/v1/transcribe",
                files={"file": ("in.wav", wav, "audio/wav")},
            )
        self.assertEqual(r.status_code, 413)
        self.assertEqual(r.json()["code"], "audio_too_long")

    def test_transcribe_empty_text(self):
        self.stt_mock.return_value = ""
        r = self.client.post(
            "/v1/transcribe",
            files={"file": ("in.wav", make_wav(seconds=0.5), "audio/wav")},
        )
        self.assertEqual(r.status_code, 422)
        self.assertEqual(r.json()["code"], "no_speech")

    def test_transcribe_stt_failure_structured(self):
        self.stt_mock.side_effect = errors.VoiceError(
            "error", "stt_failed", "Whisper exploded", http_status=500
        )
        r = self.client.post(
            "/v1/transcribe",
            files={"file": ("in.wav", make_wav(seconds=0.5), "audio/wav")},
        )
        self.assertEqual(r.status_code, 500)
        body = r.json()
        self.assertEqual(body["state"], "error")
        self.assertEqual(body["code"], "stt_failed")
        self.assertIsNotNone(app_module._last_error)

    # --- synthesize -----------------------------------------------------------
    def test_synthesize_and_fetch_audio(self):
        r = self.client.post("/v1/synthesize", json={"text": "Hi there"})
        self.assertEqual(r.status_code, 200, r.text)
        body = r.json()
        self.assertEqual(body["state"], "success")
        self.assertEqual(body["sample_rate"], 24000)
        self.assertEqual(body["text"], "Hi there")
        self.assertTrue(
            body["audio_url"].startswith("http://testserver/v1/audio/")
        )
        # Regression: TTS output must remain downloadable after request ends.
        audio = self.client.get(body["audio_url"])
        self.assertEqual(audio.status_code, 200)
        self.assertEqual(audio.headers["content-type"], "audio/wav")
        decoded, sr = audio_utils.read_wav(io.BytesIO(audio.content))
        self.assertEqual(sr, 24000)
        self.assertEqual(len(decoded), 2400)
        # Input artifacts are absent; TTS cache has exactly one file.
        self.assertEqual(list(_TEST_TMP.glob("*_in.wav")), [])
        self.assertEqual(len(list(_TEST_TMP.glob("*_tts.wav"))), 1)

    def test_synthesize_forwarded_https_url(self):
        r = self.client.post(
            "/v1/synthesize",
            json={"text": "Hi"},
            headers={
                "X-Forwarded-Proto": "https",
                "X-Forwarded-Host": "myapp.fly.dev",
            },
        )
        self.assertEqual(r.status_code, 200)
        self.assertTrue(
            r.json()["audio_url"].startswith("https://myapp.fly.dev/v1/audio/")
        )

    def test_synthesize_validation(self):
        r = self.client.post("/v1/synthesize", json={"text": "   "})
        self.assertEqual(r.status_code, 400)
        self.assertEqual(r.json()["code"], "empty_text")
        r = self.client.post("/v1/synthesize", json={"text": "x" * 401})
        self.assertEqual(r.status_code, 413)
        self.assertEqual(r.json()["code"], "text_too_long")
        r = self.client.post(
            "/v1/synthesize", json={"text": "hi", "voice": "../evil"}
        )
        self.assertEqual(r.status_code, 400)
        self.assertEqual(r.json()["code"], "invalid_voice")
        self.assertEqual(self.tts_mock.call_count, 0)

    def test_synthesize_speed_clamped(self):
        self.client.post(
            "/v1/synthesize", json={"text": "hi", "speed": 99}
        )
        self.assertEqual(self.tts_mock.call_args[0][2], 2.0)
        self.client.post(
            "/v1/synthesize", json={"text": "hi", "speed": 0.01}
        )
        self.assertEqual(self.tts_mock.call_args[0][2], 0.5)

    def test_synthesize_tts_failure(self):
        self.tts_mock.side_effect = errors.VoiceError(
            "error", "tts_failed", "Kokoro exploded", http_status=500
        )
        r = self.client.post("/v1/synthesize", json={"text": "hi"})
        self.assertEqual(r.status_code, 500)
        self.assertEqual(r.json()["code"], "tts_failed")

    # --- voice turn -----------------------------------------------------------
    def test_voice_turn_success(self):
        r = self.client.post(
            "/v1/ai-voice-turn",
            files={"file": ("in.wav", make_wav(seconds=0.6), "audio/wav")},
        )
        self.assertEqual(r.status_code, 200, r.text)
        body = r.json()
        self.assertEqual(body["state"], "success")
        self.assertEqual(body["text"], "hello robot")
        self.assertIn("stt_ms", body)
        self.assertIn("tts_ms", body)
        audio = self.client.get(body["audio_url"])
        self.assertEqual(audio.status_code, 200)
        self.assertEqual(list(_TEST_TMP.glob("*_in.wav")), [])
        self.assertEqual(list(_TEST_TMP.glob("*_trim.wav")), [])
        self.assertEqual(len(list(_TEST_TMP.glob("*_tts.wav"))), 1)

    def test_voice_turn_tts_failure_keeps_text(self):
        self.tts_mock.side_effect = RuntimeError("kokoro down")
        r = self.client.post(
            "/v1/ai-voice-turn",
            files={"file": ("in.wav", make_wav(seconds=0.6), "audio/wav")},
        )
        self.assertEqual(r.status_code, 200)
        body = r.json()
        self.assertEqual(body["state"], "error")
        self.assertEqual(body["code"], "tts_failed")
        self.assertEqual(body["text"], "hello robot")
        self.assertIsNone(body["audio_url"])

    # --- audio endpoint -------------------------------------------------------
    def test_audio_not_found_and_traversal_blocked(self):
        r = self.client.get("/v1/audio/" + "0" * 32 + "_tts.wav")
        self.assertEqual(r.status_code, 404)
        self.assertEqual(r.json()["code"], "audio_not_found")
        for bad in ("app.py", "..", "bad_name.wav", "0" * 32 + "_in.wav"):
            r = self.client.get(f"/v1/audio/{bad}")
            self.assertEqual(r.status_code, 404, bad)
        # A file that exists in TMP_DIR but is not a TTS cache name is hidden.
        ( _TEST_TMP / "secret_tts.wav").write_bytes(make_wav(seconds=0.1))
        r = self.client.get("/v1/audio/secret_tts.wav")
        self.assertEqual(r.status_code, 404)

    def test_audio_ttl_and_max_count_pruning(self):
        now = time.time()
        names = []
        for i in range(4):
            p = _TEST_TMP / (f"{i:032x}_tts.wav")
            p.write_bytes(make_wav(seconds=0.05))
            os.utime(p, (now - 100 + i, now - 100 + i))
            names.append(p)
        old = _TEST_TMP / ("f" * 32 + "_tts.wav")
        old.write_bytes(make_wav(seconds=0.05))
        os.utime(old, (now - 7200, now - 7200))

        with mock.patch.object(config.SETTINGS, "MAX_CACHED_AUDIO_FILES", 2), \
             mock.patch.object(config.SETTINGS, "AUDIO_TTL_SECONDS", 3600):
            app_module._prune_audio_cache(protect=names[-1].name)

        remaining = sorted(p.name for p in _TEST_TMP.glob("*_tts.wav"))
        self.assertFalse(old.exists(), "expired file should be removed")
        self.assertEqual(len(remaining), 2)
        self.assertIn(names[-1].name, remaining, "protected file kept")
        self.assertIn(names[-2].name, remaining, "next newest kept")

    # --- structured error envelope --------------------------------------------
    def test_error_responses_echo_request_id_header(self):
        self.stt_mock.side_effect = errors.VoiceError(
            "error", "stt_failed", "Whisper exploded", http_status=500
        )
        r = self.client.post(
            "/v1/transcribe",
            files={"file": ("in.wav", make_wav(seconds=0.5), "audio/wav")},
        )
        body = r.json()
        self.assertTrue(body["request_id"])
        self.assertEqual(r.headers.get("X-Request-Id"), body["request_id"])

    def test_missing_upload_file_is_structured_422(self):
        r = self.client.post("/v1/transcribe")
        self.assertEqual(r.status_code, 422)
        body = r.json()
        self.assertEqual(body["state"], "error")
        self.assertEqual(body["code"], "invalid_request")
        self.assertIn("file", body["message"])
        self.assertEqual(r.headers.get("X-Request-Id"), body["request_id"])

    def test_missing_json_field_is_structured_422(self):
        r = self.client.post("/v1/synthesize", json={})
        self.assertEqual(r.status_code, 422)
        body = r.json()
        self.assertEqual(body["state"], "error")
        self.assertEqual(body["code"], "invalid_request")
        self.assertIn("text", body["message"])
        self.assertEqual(r.headers.get("X-Request-Id"), body["request_id"])

    def test_unknown_route_and_method_are_structured(self):
        r = self.client.get("/v1/does-not-exist")
        self.assertEqual(r.status_code, 404)
        body = r.json()
        self.assertEqual(body["state"], "error")
        self.assertEqual(body["code"], "not_found")
        self.assertEqual(r.headers.get("X-Request-Id"), body["request_id"])
        r = self.client.delete("/v1/synthesize")
        self.assertEqual(r.status_code, 405)
        body = r.json()
        self.assertEqual(body["state"], "error")
        self.assertEqual(body["code"], "method_not_allowed")
        self.assertEqual(r.headers.get("X-Request-Id"), body["request_id"])

    # --- auth -----------------------------------------------------------------
    def test_api_key_auth(self):
        with mock.patch.object(config.SETTINGS, "API_KEY", "s3cret"):
            self.assertEqual(self.client.get("/health").status_code, 200)
            self.assertEqual(self.client.get("/").status_code, 200)
            r = self.client.get("/v1/metrics")
            self.assertEqual(r.status_code, 401)
            self.assertEqual(r.json()["code"], "auth_required")
            r = self.client.get("/v1/metrics", headers={"X-API-Key": "wrong"})
            self.assertEqual(r.status_code, 401)
            r = self.client.get("/v1/metrics", headers={"X-API-Key": "s3cret"})
            self.assertEqual(r.status_code, 200)
            r = self.client.post("/v1/synthesize", json={"text": "hi"})
            self.assertEqual(r.status_code, 401)
            r = self.client.post(
                "/v1/synthesize",
                json={"text": "hi"},
                headers={"X-API-Key": "s3cret"},
            )
            self.assertEqual(r.status_code, 200)
            audio_path = r.json()["audio_url"].replace("http://testserver", "")
            self.assertEqual(self.client.get(audio_path).status_code, 401)
            self.assertEqual(
                self.client.get(
                    audio_path, headers={"X-API-Key": "s3cret"}
                ).status_code,
                200,
            )

    def test_api_key_checked_before_validation_and_routing(self):
        with mock.patch.object(config.SETTINGS, "API_KEY", "s3cret"):
            # Missing key + missing JSON field: auth wins over validation.
            r = self.client.post("/v1/synthesize", json={})
            self.assertEqual(r.status_code, 401)
            self.assertEqual(r.json()["code"], "auth_required")
            # Missing key + malformed JSON body: still 401.
            r = self.client.post(
                "/v1/synthesize",
                content=b"{not json",
                headers={"Content-Type": "application/json"},
            )
            self.assertEqual(r.status_code, 401)
            self.assertEqual(r.json()["code"], "auth_required")
            # Missing key + unknown /v1 path: 401, existence not revealed.
            r = self.client.get("/v1/does-not-exist")
            self.assertEqual(r.status_code, 401)
            self.assertEqual(r.json()["code"], "auth_required")
            # Missing key + oversized upload declared: still 401.
            r = self.client.post(
                "/v1/transcribe",
                content=b"x",
                headers={
                    "Content-Type": "audio/wav",
                    "Content-Length": str(50 * 1024 * 1024),
                },
            )
            self.assertEqual(r.status_code, 401)
            # Non-ASCII wrong key is rejected cleanly (not a 500).
            r = self.client.get(
                "/v1/metrics",
                headers=[(b"X-API-Key", "wr\u00f6ng".encode("latin-1"))],
            )
            self.assertEqual(r.status_code, 401)
            self.assertEqual(r.json()["code"], "auth_required")
            self.assertEqual(r.headers.get("X-Request-Id"), r.json()["request_id"])
            # Auth header is not required for public paths.
            self.assertEqual(self.client.get("/").status_code, 200)


class ModelWrapperTests(unittest.TestCase):
    def test_stt_load_uses_cpu_float32_and_english_for_multilingual(self):
        import stt

        calls = {}

        class FakePipe:
            def __init__(self, task, **kwargs):
                calls.update(kwargs)
            def __call__(self, path, **kwargs):
                calls["call"] = kwargs
                return {"text": "  hello   world "}

        fake = types.SimpleNamespace(pipeline=FakePipe)
        with mock.patch.object(stt, "pipeline", FakePipe, create=True), \
             mock.patch.object(stt.torch.cuda, "is_available", return_value=False):
            s = stt.WhisperSTT("openai/whisper-large-v3-turbo", device="auto")
            s.load()
            text = s.transcribe("x.wav")
        self.assertEqual(text, "hello world")
        self.assertEqual(calls["device"], "cpu")
        self.assertIs(calls["torch_dtype"], stt.torch.float32)
        self.assertEqual(
            calls["call"]["generate_kwargs"], {"language": "en", "task": "transcribe"}
        )

    def test_stt_english_only_model_omits_language_hint(self):
        import stt

        calls = {}
        class FakePipe:
            def __init__(self, task, **kwargs):
                pass
            def __call__(self, path, **kwargs):
                calls["call"] = kwargs
                return {"text": "ok"}
        with mock.patch.object(stt, "pipeline", FakePipe), \
             mock.patch.object(stt.torch.cuda, "is_available", return_value=False):
            s = stt.WhisperSTT("openai/whisper-small.en")
            s.load()
            s.transcribe("x.wav")
        self.assertNotIn("generate_kwargs", calls["call"])

    def test_tts_load_cpu_and_result_audio(self):
        import tts

        fake_torch = types.SimpleNamespace(
            cuda=types.SimpleNamespace(is_available=lambda: False)
        )

        class FakeKModel:
            def __init__(self, repo_id=None):
                self.repo_id = repo_id
                self.moved = None
            def to(self, device):
                self.moved = device
                return self
            def eval(self):
                return self

        class FakeKPipeline:
            def __init__(self, lang_code, repo_id=None, model=None, device=None):
                self.model = model
                self.lang_code = lang_code
            def __call__(self, text, voice=None, speed=1, split_pattern=None):
                yield types.SimpleNamespace(audio=np.full(240, 0.5, dtype=np.float32))

        fake_kokoro = types.SimpleNamespace(KModel=FakeKModel, KPipeline=FakeKPipeline)

        # Patch torch/kokoro imports used inside tts.load via sys.modules
        with mock.patch.dict(sys.modules, {"torch": fake_torch, "kokoro": fake_kokoro}):
            t = tts.KokoroTTS("hexgrad/Kokoro-82M", device="auto")
            t.load()
            audio, sr = t.synthesize("hello", voice="af_bella", speed=1.0)
        self.assertEqual(t.device, "cpu")
        self.assertEqual(t._model.moved, "cpu")
        self.assertEqual(sr, 24000)
        self.assertEqual(len(audio), 240)
        self.assertAlmostEqual(float(np.max(np.abs(audio))), 0.90, places=4)


if __name__ == "__main__":
    unittest.main(verbosity=2)

