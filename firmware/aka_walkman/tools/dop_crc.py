#!/usr/bin/env python3
"""CRC-32 of the DoP words the player must send for a DSF or DFF file.

  dop_crc.py <file.dsf|file.dff>

Prints "crc32_first100k=<hex>", which the device logs as
"dsd: crc32_first100k=<hex>". A word is one channel of one DoP frame, left
aligned in 32 bits (marker, then 16 DSD bits, oldest first), little-endian, left
before right. A shorter file is summed to its end.

Exit codes: 0 done, 1 not a playable file, 2 bad arguments.
"""
import struct
import sys
import zlib
from pathlib import Path

WORDS = 100000
CHANNELS = 2
FRAMES = WORDS // CHANNELS
FRAME_BYTES = 2  # of DSD data per channel
MARKERS = (0x05, 0xFA)
SILENCE = 0x69
DSF_BLOCK_BYTES = 4096
DSF_HEADER_BYTES = 28 + 52 + 12
BIT_REVERSED = bytes(int(f"{value:08b}"[::-1], 2) for value in range(256))
EXIT_FAILED = 1
EXIT_USAGE = 2


class BadFile(Exception):
    pass


def _dsf_channels(data: bytes) -> "list[bytes]":
    """Both channels, oldest bit on top, from a whole DSF file."""
    fields = struct.unpack_from("<4sQIIIIIIQI", data, 28)
    _, fmt_bytes, _, format_id, _, channels, _, bits, samples, block = fields
    if (format_id, channels, bits, block) != (0, CHANNELS, 1, DSF_BLOCK_BYTES):
        raise BadFile("not a stereo, LSB-first, raw DSD file")
    start = 28 + fmt_bytes
    name, size = struct.unpack_from("<4sQ", data, start)
    if name != b"data":
        raise BadFile("no data chunk")
    sound = data[start + 12:start + size]
    pair = DSF_BLOCK_BYTES * CHANNELS
    length = (samples + 7) // 8
    channels = [
        b"".join(sound[at + channel * DSF_BLOCK_BYTES:at + (channel + 1) * DSF_BLOCK_BYTES]
                 for at in range(0, len(sound), pair))[:length].translate(BIT_REVERSED)
        for channel in range(CHANNELS)]
    # A truncated file may end inside a block pair: play what both channels have.
    shortest = min(len(channel) for channel in channels)
    return [channel[:shortest] for channel in channels]


def _dff_chunks(data: bytes, at: int, end: int):
    while at + 12 <= end:
        name, size = struct.unpack_from(">4sQ", data, at)
        yield name, at + 12, size
        at += 12 + size + (size & 1)


def _dff_channels(data: bytes) -> "list[bytes]":
    """Both channels from a whole DSDIFF file, which interleaves them by byte."""
    if data[12:16] != b"DSD ":
        raise BadFile("not a DSDIFF file")
    channels = 0
    for name, body, size in _dff_chunks(data, 16, len(data)):
        if name == b"PROP":
            for sub, sub_body, _ in _dff_chunks(data, body + 4, body + size):
                if sub == b"CHNL":
                    channels = struct.unpack_from(">H", data, sub_body)[0]
                if sub == b"CMPR" and data[sub_body:sub_body + 4] != b"DSD ":
                    raise BadFile("compressed data")
        if name == b"DSD ":
            if channels != CHANNELS:
                raise BadFile("not a stereo file")
            sound = data[body:body + size]
            usable = len(sound) - len(sound) % CHANNELS
            return [sound[channel:usable:CHANNELS] for channel in range(CHANNELS)]
    raise BadFile("no sound data")


def dop_words(data: bytes, frames: int = FRAMES) -> bytes:
    """Up to `frames` DoP frames of a file, as the bytes of the 32-bit words."""
    if data[:4] == b"DSD " and len(data) >= DSF_HEADER_BYTES:
        channels = _dsf_channels(data)
    elif data[:4] == b"FRM8":
        channels = _dff_channels(data)
    else:
        raise BadFile("neither DSF nor DFF")
    count = min(frames, (len(channels[0]) + 1) // FRAME_BYTES)
    padded = [sound + bytes([SILENCE]) for sound in channels]
    words = (
        MARKERS[frame & 1] << 24 | sound[2 * frame] << 16 | sound[2 * frame + 1] << 8
        for frame in range(count) for sound in padded)
    return struct.pack(f"<{count * CHANNELS}I", *words)


def main(argv: "list[str]") -> int:
    if len(argv) != 1:
        print("usage: dop_crc.py <file.dsf|file.dff>", file=sys.stderr)
        return EXIT_USAGE
    try:
        words = dop_words(Path(argv[0]).read_bytes())
    except (BadFile, OSError, struct.error) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_FAILED
    print(f"crc32_first100k={zlib.crc32(words):08x}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
