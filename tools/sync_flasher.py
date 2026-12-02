#!/usr/bin/env python3
"""把本仓库的烧录页同步到主站仓库（pengxingyuan-blog）。

主站 `pengxingyuan.top` 由 `pengxingyuan-blog` 仓库自动部署，它的
`flash/` 目录就是线上烧录页。本仓库的 `docs/flash/` 是**源**，这个脚本
把源推过去，推完主站大约 20 秒自动更新。

用法：

    set GH_TOKEN=ghp_xxx        # Windows
    export GH_TOKEN=ghp_xxx     # bash
    python tools/sync_flasher.py

GH_TOKEN 需要有 `pengxingyuan-blog` 的写权限。脚本不含任何密钥。
"""
from __future__ import annotations

import base64
import json
import os
import ssl
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "docs" / "flash"
REPO = "pengxingyuan/pengxingyuan-blog"
BRANCH = "main"
TOKEN = os.environ.get("GH_TOKEN", "")

CTX = ssl.create_default_context()


def api(url: str, data=None, method=None):
    headers = {
        "Authorization": "token " + TOKEN,
        "User-Agent": "flasher-sync",
        "Accept": "application/vnd.github+json",
        "Content-Type": "application/json",
    }
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    with urllib.request.urlopen(req, timeout=300, context=CTX) as r:
        raw = r.read()
        return json.loads(raw.decode()) if raw else None


def get_sha(path: str) -> str | None:
    try:
        return api(f"https://api.github.com/repos/{REPO}/contents/{path}?ref={BRANCH}")["sha"]
    except Exception:
        return None


def put(path: str, content: bytes, message: str) -> str:
    payload = {
        "message": message,
        "content": base64.b64encode(content).decode(),
        "branch": BRANCH,
    }
    sha = get_sha(path)
    if sha:
        payload["sha"] = sha
    res = api(f"https://api.github.com/repos/{REPO}/contents/{path}",
              data=json.dumps(payload).encode(), method="PUT")
    return res["commit"]["sha"][:8]


def main() -> None:
    if not TOKEN:
        raise SystemExit("GH_TOKEN is required")

    manifest = json.loads((SRC / "manifest.json").read_text(encoding="utf-8"))
    version = manifest["version"]
    bin_rel = manifest["builds"][0]["parts"][0]["path"]
    message = f"flash: update flasher to v{version}"

    targets = [
        ("manifest.json", SRC / "manifest.json"),
        ("index.html", SRC / "index.html"),
        (bin_rel, SRC / bin_rel),
    ]

    for rel, local in targets:
        if not local.exists():
            raise SystemExit(f"missing local file: {local}")
        sha = put(f"flash/{rel}", local.read_bytes(), message)
        print(f"  pushed flash/{rel}  ({local.stat().st_size:,} B)  commit {sha}")

    print(f"\nOK -> https://pengxingyuan.top/flash/  (v{version})")
    print("主站由 pengxingyuan-blog 自动部署，约 20 秒后生效。")


if __name__ == "__main__":
    main()
