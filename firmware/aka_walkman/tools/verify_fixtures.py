#!/usr/bin/env python3
"""Check every entry of a fixture pack's manifest.json against its files.

  verify_fixtures.py <dir>

Exit codes: 0 all match, 1 something does not, 3 ffmpeg or ffprobe is missing.
"""
import json
import shutil
import sys
from pathlib import Path

sys.dont_write_bytecode = True

from fixture_probe import ToolError, crc32_hex, decode_s32, measure  # noqa: E402

REQUIRED_TOOLS = ("ffmpeg", "ffprobe")
RMS_TOLERANCE_DB = 0.01
# Entry keys that say how to measure, not what was measured.
DESCRIPTIVE_KEYS = ("name", "kind", "format", "lossless")


def _same(field: str, expected: object, actual: object) -> bool:
    if field == "rms_dbfs" and isinstance(actual, list):
        return len(expected) == len(actual) and all(
            abs(a - b) <= RMS_TOLERANCE_DB for a, b in zip(expected, actual))
    return expected == actual


def check_entry(folder: Path, entry: dict) -> "list[str]":
    name = entry["name"]
    path = folder / name
    if not path.is_file():
        return [f"{name}: file not found"]
    try:
        actual = measure(path, entry["kind"], entry["format"], entry["lossless"])
    except (ToolError, ValueError) as error:
        return [f"{name}: {error}"]
    return [f"{name}: {field} expected {expected} got {actual.get(field)}"
            for field, expected in entry.items()
            if field not in DESCRIPTIVE_KEYS and not _same(field, expected, actual.get(field))]


def check_gapless(folder: Path, expected: str) -> "list[str]":
    try:
        actual = crc32_hex(decode_s32(folder / "test" / "gapless_a.flac"),
                           decode_s32(folder / "test" / "gapless_b.flac"))
    except ToolError as error:
        return [f"gapless_ab_pcm_crc32_s32: {error}"]
    if actual == expected:
        return []
    return [f"gapless_ab_pcm_crc32_s32: expected {expected} got {actual}"]


def main(argv: "list[str]") -> int:
    if len(argv) != 1:
        print("usage: verify_fixtures.py <dir>", file=sys.stderr)
        return 2
    for tool in REQUIRED_TOOLS:
        if not shutil.which(tool):
            print(f"error: {tool} not found", file=sys.stderr)
            return 3
    folder = Path(argv[0])
    try:
        manifest = json.loads((folder / "manifest.json").read_bytes())
        entries = manifest["files"]
        if not entries:
            raise ValueError("it lists no files")
        problems = [p for entry in entries for p in check_entry(folder, entry)]
        problems += check_gapless(folder, manifest["gapless_ab_pcm_crc32_s32"])
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f"error: bad or unreadable manifest in {folder}: {error}", file=sys.stderr)
        return 1
    for problem in problems:
        print(f"FAIL {problem}")
    if problems:
        return 1
    print(f"OK: {len(entries)} files match the manifest")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
