"""Small synchronous client for NVIDIA's OpenAI-compatible NIM chat API."""

from __future__ import annotations

import json
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

from errors import STATE_ERROR, STATE_RETRY, VoiceError

NIM_CHAT_URL = "https://integrate.api.nvidia.com/v1/chat/completions"
SYSTEM_PROMPT = (
    "You are Project Buddy, a friendly voice companion robot. "
    "Answer the user's request directly in natural spoken English. "
    "Keep replies concise, usually one or two short sentences, and under "
    "300 characters. Do not use markdown, lists, stage directions, or "
    "mention that you are an AI unless asked."
)


def generate_reply(
    user_text: str,
    *,
    api_key: str,
    model: str,
    timeout_seconds: float = 45.0,
    max_tokens: int = 128,
) -> str:
    """Generate a concise spoken response through NVIDIA NIM."""
    payload = {
        "model": model,
        "messages": [
            {"role": "system", "content": SYSTEM_PROMPT},
            {"role": "user", "content": user_text},
        ],
        "max_tokens": max(32, min(int(max_tokens), 256)),
        "temperature": 0.6,
        "stream": False,
        "chat_template_kwargs": {"enable_thinking": False},
    }
    request = Request(
        NIM_CHAT_URL,
        data=json.dumps(payload).encode("utf-8"),
        headers={
            "Authorization": f"Bearer {api_key}",
            "Content-Type": "application/json",
            "Accept": "application/json",
        },
        method="POST",
    )

    try:
        with urlopen(request, timeout=max(1.0, float(timeout_seconds))) as res:
            result = json.loads(res.read().decode("utf-8"))
    except HTTPError as exc:
        if exc.code == 429:
            raise VoiceError(
                STATE_RETRY,
                "nim_rate_limited",
                "NVIDIA NIM is rate limited; please try again shortly.",
                http_status=503,
                retry_after=15,
            ) from exc
        if exc.code >= 500:
            raise VoiceError(
                STATE_RETRY,
                "nim_unavailable",
                "NVIDIA NIM is temporarily unavailable.",
                http_status=503,
                retry_after=8,
            ) from exc
        raise VoiceError(
            STATE_ERROR,
            "nim_request_rejected",
            f"NVIDIA NIM rejected the request (HTTP {exc.code}).",
            http_status=502,
        ) from exc
    except (TimeoutError, URLError) as exc:
        raise VoiceError(
            STATE_RETRY,
            "nim_timeout",
            "NVIDIA NIM did not respond in time.",
            http_status=503,
            retry_after=8,
        ) from exc
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise VoiceError(
            STATE_ERROR,
            "nim_invalid_response",
            "NVIDIA NIM returned an invalid response.",
            http_status=502,
        ) from exc

    try:
        answer = result["choices"][0]["message"]["content"]
    except (KeyError, IndexError, TypeError) as exc:
        raise VoiceError(
            STATE_ERROR,
            "nim_invalid_response",
            "NVIDIA NIM returned no assistant message.",
            http_status=502,
        ) from exc

    if not isinstance(answer, str) or not answer.strip():
        raise VoiceError(
            STATE_ERROR,
            "nim_empty_response",
            "NVIDIA NIM returned an empty assistant message.",
            http_status=502,
        )
    return " ".join(answer.split())


__all__ = ["NIM_CHAT_URL", "generate_reply"]
