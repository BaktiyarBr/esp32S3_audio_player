#!/usr/bin/env python3
"""Checks the cover on the now-playing screen against the cover from `tags`.

  compare_cover.py <log> [--look cassette|loud] [--crc <8 hex digits>]

<log> is a board log ("-": standard input) with an `lcd dump` of the track card
(hold the knob on now playing). The 32x32 pixels where the card of that look has
its cover, in the first dump of the log, are packed like the bitmap of `tags`
(4 bytes a row, leftmost pixel in the highest bit, a set bit is dark) and their
CRC-32 is compared with the last `cover: ... crc32=` line of the same log,
or with --crc (as tools/dither_ref.py prints it).

Exit codes: 0 they match, 1 they differ, 2 bad arguments or nothing to compare.
"""
import argparse
import re
import sys
import zlib

SIDE = 32
# The top left corner of the cover on each look's card.
COVER_AT = {"cassette": (4, 4), "loud": (0, 0)}
SCREEN_WIDTH = 84
DUMP_BEGIN = "lcd: dump begin"
DUMP_END = "lcd: dump end"
COVER_LINE = re.compile(r"cover: src=\S+ 32x32 crc32=([0-9a-f]{8})")
EXIT_MATCH, EXIT_DIFFERS, EXIT_NOTHING = 0, 1, 2


def first_dump(lines: "list[str]") -> "list[str]":
    """The pixel rows of the first complete dump, [] without one."""
    current: "list[str] | None" = None
    for line in lines:
        if DUMP_BEGIN in line:
            current = []
        elif DUMP_END in line and current is not None:
            return current
        elif current is not None and len(line) == SCREEN_WIDTH and set(line) <= {"#", "."}:
            current.append(line)
    return []


def cover_block(rows: "list[str]", at: "tuple[int, int]") -> bytes:
    left, top = at
    block = "".join(row[left:left + SIDE] for row in rows[top:top + SIDE])
    bits = block.replace("#", "1").replace(".", "0")
    return int(bits, 2).to_bytes(SIDE * SIDE // 8, "big")


def main(argv: "list[str]") -> int:
    parser = argparse.ArgumentParser(description="Compare the shown cover with the tags'.")
    parser.add_argument("log", help='board log with an lcd dump, "-" for standard input')
    parser.add_argument("--look", choices=COVER_AT, default="cassette", help="of the card")
    parser.add_argument("--crc", help="expected CRC-32 instead of the log's cover line")
    args = parser.parse_args(argv)

    try:
        if args.log == "-":
            data = sys.stdin.buffer.read()
        else:
            with open(args.log, "rb") as log:
                data = log.read()
    except OSError as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_NOTHING
    lines = data.decode(errors="replace").splitlines()

    at = COVER_AT[args.look]
    rows = first_dump(lines)
    if len(rows) < at[1] + SIDE:
        print("error: no complete lcd dump in the log", file=sys.stderr)
        return EXIT_NOTHING
    found = [match.group(1) for match in map(COVER_LINE.search, lines) if match]
    expected = args.crc.lower() if args.crc else found[-1] if found else None
    if expected is None:
        print("error: no cover line in the log and no --crc", file=sys.stderr)
        return EXIT_NOTHING

    block = cover_block(rows, at)
    shown = f"{zlib.crc32(block):08x}"
    same = shown == expected
    print(f"shown crc32={shown} expected crc32={expected} {'match' if same else 'DIFFERENT'}")
    return EXIT_MATCH if same and any(block) else EXIT_DIFFERS


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
