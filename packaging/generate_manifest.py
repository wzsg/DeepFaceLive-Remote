#!/usr/bin/env python3
"""
Generate `latest.json` auto-update manifest for GitHub Releases.
Computes file sizes and SHA-256 checksums for all built platform installers.
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import subprocess
from pathlib import Path
from typing import Dict, Optional

ASSET_KEY_MAP = {
    "DeepFaceLiveRemote-windows-x64-setup.exe": "windows-x64-setup",
    "DeepFaceLiveRemote-windows-x64-portable.zip": "windows-x64-portable",
    "DeepFaceLiveRemote-macos-arm64.dmg": "macos-arm64-dmg",
    "DeepFaceLiveRemote-linux-x86_64.AppImage": "linux-x64-appimage",
    "DeepFaceLiveRemote-linux-amd64.deb": "linux-x64-deb",
}


def sha256_of_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def extract_git_release_notes(tag: str) -> str:
    # 1. Try annotated tag message
    try:
        out = subprocess.check_output(
            ["git", "tag", "-l", "--format=%(contents)", tag],
            text=True,
            stderr=subprocess.DEVNULL,
        ).strip()
        if out:
            return out
    except Exception:
        pass

    # 2. Fall back to recent commit subjects
    try:
        prev_tag = subprocess.check_output(
            ["git", "describe", "--tags", "--abbrev=0", f"{tag}^"],
            text=True,
            stderr=subprocess.DEVNULL,
        ).strip()
        rev_range = f"{prev_tag}..{tag}"
    except Exception:
        rev_range = "-n 10"

    try:
        cmd = ["git", "log", "--pretty=format:- %s"]
        cmd.extend(rev_range.split())
        out = subprocess.check_output(cmd, text=True, stderr=subprocess.DEVNULL).strip()
        if out:
            return out
    except Exception:
        pass

    return f"Release {tag}"


def build_manifest(
    repo: str,
    tag: str,
    assets_dir: Path,
    base_download_url: Optional[str] = None,
    notes_override: Optional[str] = None,
) -> dict:
    version = tag[1:] if tag.startswith("v") else tag
    if base_download_url is None:
        base_download_url = f"https://github.com/{repo}/releases/download/{tag}"
    base_download_url = base_download_url.rstrip("/")

    notes_text = notes_override if notes_override else extract_git_release_notes(tag)

    assets: Dict[str, dict] = {}
    for filename, key in ASSET_KEY_MAP.items():
        fpath = assets_dir / filename
        if not fpath.is_file():
            continue
        assets[key] = {
            "name": filename,
            "url": f"{base_download_url}/{filename}",
            "size": fpath.stat().st_size,
            "sha256": sha256_of_file(fpath),
        }

    if not assets:
        raise RuntimeError(f"No matching installer assets found in {assets_dir}")

    published_at = (
        dt.datetime.now(dt.timezone.utc)
        .replace(microsecond=0)
        .isoformat()
        .replace("+00:00", "Z")
    )

    return {
        "version": version,
        "tag": tag,
        "published_at": published_at,
        "force_update": False,
        "notes": {
            "en_US": notes_text,
            "zh_CN": notes_text,
            "ko_KR": notes_text,
        },
        "assets": assets,
    }


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate latest.json update manifest")
    parser.add_argument("--repo", required=True, help="GitHub owner/repo (e.g. wzsg/DeepFaceLive-Remote)")
    parser.add_argument("--tag", required=True, help="Release git tag (e.g. v0.2.0)")
    parser.add_argument("--assets-dir", required=True, type=Path, help="Directory containing release binaries")
    parser.add_argument("--output", required=True, type=Path, help="Output path for latest.json")
    parser.add_argument("--base-url", default=None, help="Optional override base download URL (for testing)")
    parser.add_argument("--notes", default=None, help="Optional release notes text override")
    args = parser.parse_args()

    manifest = build_manifest(
        repo=args.repo,
        tag=args.tag,
        assets_dir=args.assets_dir,
        base_download_url=args.base_url,
        notes_override=args.notes,
    )
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"Generated {args.output} for version {manifest['version']} ({len(manifest['assets'])} assets).")


if __name__ == "__main__":
    main()
