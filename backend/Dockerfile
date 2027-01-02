# Project Buddy V2 — voice proxy backend (Fly.io / any Docker host)
# CPU-only FastAPI image: English Whisper STT + Kokoro-82M TTS.
# For an NVIDIA GPU host, swap the torch wheel index below for the CUDA
# wheels; the app selects CUDA automatically when it is available.

FROM python:3.12-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    PIP_NO_CACHE_DIR=1 \
    HF_HOME=/root/.cache/huggingface \
    PORT=8080 \
    TMP_DIR=/tmp/project-buddy

WORKDIR /app

# ffmpeg/libsndfile for Whisper audio loading, espeak-ng for Kokoro's
# out-of-dictionary pronunciation fallback.
RUN apt-get update && apt-get install -y --no-install-recommends \
        ffmpeg \
        libsndfile1 \
        espeak-ng \
    && rm -rf /var/lib/apt/lists/*

# CPU-only PyTorch wheel keeps the image small (no CUDA runtime).
# Pin <2.16: curated-transformers (used by misaki[en] via spaCy) imports
# torch.jit.script, which torch 2.16 removed.
RUN pip install --no-cache-dir --index-url https://download.pytorch.org/whl/cpu "torch==2.14.1"

COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt

# Kokoro's English G2P (misaki) loads spaCy's en_core_web_sm; bake it in so
# startup never tries to pip-install a model at runtime.
RUN python -m spacy download en_core_web_sm

# Optional: bake the default models into the image so cold starts skip
# Hugging Face downloads. Set --build-arg PRELOAD_MODELS=0 to disable.
ARG PRELOAD_MODELS=1
ARG PRELOAD_STT_MODEL=openai/whisper-base.en
RUN if [ "$PRELOAD_MODELS" = "1" ]; then \
      python -c "from huggingface_hub import snapshot_download; \
snapshot_download('${PRELOAD_STT_MODEL}', allow_patterns=['*.json', '*.txt', 'model.safetensors']); \
snapshot_download('hexgrad/Kokoro-82M', allow_patterns=['config.json', 'kokoro-v1_0.pth', 'voices/*.pt'])"; \
    fi

COPY app.py config.py errors.py audio_utils.py nim_client.py stt.py tts.py ./

EXPOSE 8080

# --proxy-headers + forwarded-allow-ips keep https:// audio URLs correct
# behind the Fly.io proxy.
CMD ["sh", "-c", "exec uvicorn app:app --host 0.0.0.0 --port ${PORT:-8080} --proxy-headers --forwarded-allow-ips='*'"]
