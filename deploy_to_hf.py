#!/usr/bin/env python3
"""deploy_to_hf.py

Deploys the Project Buddy V2 voice proxy backend to your Hugging Face Space
using the huggingface_hub Python API (no git authentication required).

Prerequisites:
    pip install huggingface_hub
    hf auth login   (run once)

Usage:
    python deploy_to_hf.py
"""

from __future__ import annotations

import sys
from pathlib import Path

try:
    from huggingface_hub import HfApi
except ImportError as exc:
    print("ERROR: huggingface_hub is not installed. Run:  pip install huggingface_hub")
    sys.exit(1)

SPACE_ID = "Allegedcarrot4/project-buddy-v2"

FILES_TO_UPLOAD = [
    "app.py",
    "config.py",
    "errors.py",
    "audio_utils.py",
    "stt.py",
    "tts.py",
    "requirements.txt",
    "README.md",
    ".gitignore",
    "deploy_to_hf.py",
]

SOURCE_DIR = Path(__file__).resolve().parent


def main() -> None:
    api = HfApi()

    # Verify we're logged in
    try:
        whoami = api.whoami()
    except Exception as exc:  # noqa: BLE001
        print(f"ERROR: Not logged in to Hugging Face. Run:  hf auth login")
        print(f"Details: {exc}")
        sys.exit(1)

    print(f"Authenticated as: {whoami.get('name', 'unknown')}")
    print(f"Target Space: {SPACE_ID}")
    print()

    missing = [f for f in FILES_TO_UPLOAD if not (SOURCE_DIR / f).exists()]
    if missing:
        print(f"ERROR: Missing source files: {missing}")
        sys.exit(1)

    for filename in FILES_TO_UPLOAD:
        local_path = SOURCE_DIR / filename
        print(f"Uploading {filename} ...")
        try:
            api.upload_file(
                path_or_fileobj=str(local_path),
                path_in_repo=filename,
                repo_id=SPACE_ID,
                repo_type="space",
                commit_message=f"Deploy Project Buddy V2 backend: {filename}",
            )
            print(f"  OK: {filename}")
        except Exception as exc:  # noqa: BLE001
            print(f"  FAILED: {filename} — {exc}")
            sys.exit(1)

    print()
    print("=== Deployment complete ===")
    print(f"Space URL: https://huggingface.co/spaces/{SPACE_ID}")
    print(f"Build status: https://huggingface.co/spaces/{SPACE_ID}")
    print()
    print("Next steps:")
    print("1. Wait for the build to finish (check the Builds tab on your Space page).")
    print("2. Test: curl https://Allegedcarrot4-project-buddy-v2.hf.space/health")
    print(
        "3. For API-key protection, add SPACE_API_KEY as a Space secret "
        "(Settings -> Variables and secrets)."
    )
    print(
        "First call after sleep will be slow (cold start: ~1-2 min for model load)."
    )


if __name__ == "__main__":
    main()
