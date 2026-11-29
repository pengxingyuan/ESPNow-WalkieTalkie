#!/usr/bin/env python3
"""Create the v1.1.0 GitHub release and upload firmware assets.

Requires GH_TOKEN in the environment. This script is intentionally not part of
the firmware build; it is a one-shot release helper and contains no secrets.
"""
from __future__ import annotations

import json
import os
import sys
import urllib.parse
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TAG = "v1.1.0"
REPO = "pengxingyuan/ESPNow-WalkieTalkie"
TOKEN = os.environ.get("GH_TOKEN", "")
if not TOKEN:
    raise SystemExit("GH_TOKEN is required")

HEADERS = {
    "Authorization": "token " + TOKEN,
    "User-Agent": "ESPNow-WalkieTalkie-release",
    "Accept": "application/vnd.github+json",
}


def api(url: str, data: bytes | None = None, method: str | None = None, ctype: str = "application/json"):
    headers = dict(HEADERS)
    headers["Content-Type"] = ctype
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    with urllib.request.urlopen(req, timeout=120) as r:
        raw = r.read()
        return json.loads(raw.decode("utf-8")) if raw else None


def main() -> None:
    notes = (ROOT / "release" / TAG / "RELEASE_NOTES.md").read_text(encoding="utf-8")
    payload = json.dumps(
        {
            "tag_name": TAG,
            "name": "v1.1.0 — Open Source Edition",
            "body": notes,
            "draft": False,
            "prerelease": False,
        }
    ).encode("utf-8")
    rel = api(f"https://api.github.com/repos/{REPO}/releases", payload, "POST")
    print(f"release created: id={rel['id']} url={rel['html_url']}")

    for name in (
        "walkie-talkie-esp32s3-v1.1.0-merged.bin",
        "esp8266-web_chat-v1.1.0.bin",
    ):
        path = ROOT / "release" / TAG / name
        data = path.read_bytes()
        url = (
            f"https://uploads.github.com/repos/{REPO}/releases/{rel['id']}/assets"
            f"?name={urllib.parse.quote(name)}"
        )
        asset = api(url, data, "POST", "application/octet-stream")
        print(f"uploaded: {asset['name']} ({asset['size']} bytes) {asset['browser_download_url']}")

    print("done")


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(f"ERROR: {type(exc).__name__}: {exc}", file=sys.stderr)
        raise
