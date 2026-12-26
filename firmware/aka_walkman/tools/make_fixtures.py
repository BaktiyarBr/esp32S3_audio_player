#!/usr/bin/env python3
"""Write the SD card test fixture pack and its manifest.json.

  make_fixtures.py --out <dir> [--force]                the fixture pack
  make_fixtures.py --library <N> --out <dir> [--force]  N short tracks in <dir>/lib/

Exit codes: 0 done, 1 an encoder failed, 2 bad arguments or <dir> is not
empty, 3 a required tool is missing.
"""
import argparse
import json
import shutil
import sys
import tempfile
from pathlib import Path

sys.dont_write_bytecode = True

import fixture_library  # noqa: E402
import fixture_pack  # noqa: E402
from fixture_probe import ToolError, crc32_hex, decode_s32, measure  # noqa: E402

REQUIRED_TOOLS = ("ffmpeg", "ffprobe", "flac", "lame")
MANIFEST_NAME = "manifest.json"
MANIFEST_VERSION = 1
EXIT_FAILED = 1
EXIT_USAGE = 2
EXIT_NO_TOOL = 3


def _entry(out: Path, fixture: fixture_pack.Fixture) -> dict:
    fields = measure(out / fixture.name, fixture.kind, fixture.format, fixture.lossless)
    measured = {key: value for key, value in fields.items() if key != "tags"}
    entry = {"name": fixture.name, "kind": fixture.kind, "format": fixture.format,
             "lossless": fixture.lossless, **measured}
    return {**entry, "tags": fixture.tags} if fixture.tags else entry


def write_pack(out: Path, work: Path) -> None:
    for folder in ("test", "Podcasts"):
        (out / folder).mkdir(exist_ok=True)
    folders = fixture_pack.Folders(out, work)
    built = [build(folders) for build in fixture_pack.BUILDERS]
    fixtures = sorted((f for part in built for f in part.fixtures), key=lambda f: f.name)
    missing = [name for part in built for name in part.missing]
    manifest = {
        "version": MANIFEST_VERSION,
        "files": [_entry(out, fixture) for fixture in fixtures],
        "missing": missing,
        "gapless_ab_pcm_crc32_s32": crc32_hex(
            decode_s32(out / "test" / "gapless_a.flac"),
            decode_s32(out / "test" / "gapless_b.flac")),
    }
    (out / MANIFEST_NAME).write_bytes(
        (json.dumps(manifest, indent=1, sort_keys=True) + "\n").encode())
    for name in missing:
        print(f"MISSING: {name}")
    print(f"wrote {len(fixtures)} files and {MANIFEST_NAME} to {out}")


def _library_size(text: str) -> int:
    limit = fixture_library.MAX_TRACKS
    if not text.isdecimal() or not 1 <= int(text) <= limit:
        raise argparse.ArgumentTypeError(f"must be a whole number from 1 to {limit}")
    return int(text)


def _parse(argv: "list[str]") -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Write the SD test fixture pack.")
    parser.add_argument("--out", required=True, type=Path, help="folder to write into")
    parser.add_argument("--library", type=_library_size, metavar="N",
                        help="write N short tracks under <out>/lib/ instead of the pack")
    parser.add_argument("--force", action="store_true",
                        help="write into a folder that is not empty")
    return parser.parse_args(argv)


def main(argv: "list[str]") -> int:
    args = _parse(argv)
    for tool in REQUIRED_TOOLS:
        if not shutil.which(tool):
            print(f"error: {tool} not found", file=sys.stderr)
            return EXIT_NO_TOOL
    try:
        if args.out.exists() and not args.out.is_dir():
            print(f"error: {args.out} is not a directory", file=sys.stderr)
            return EXIT_USAGE
        if args.out.is_dir() and any(args.out.iterdir()) and not args.force:
            print(f"error: {args.out} is not empty (use --force)", file=sys.stderr)
            return EXIT_USAGE
        args.out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="fixtures-") as work:
            if args.library:
                fixture_library.write_library(args.out, args.library, Path(work))
                print(f"wrote {args.library} tracks to {args.out / 'lib'}")
            else:
                # A run that fails halfway must not leave an old manifest behind.
                (args.out / MANIFEST_NAME).unlink(missing_ok=True)
                write_pack(args.out, Path(work))
    except (ToolError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_FAILED
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
