#!/usr/bin/env python3
"""Writes vectors.h, the small encoded streams that the host tests decode.

  make_vectors.py [--fdkaac <encoder>]

Needs ffmpeg. The HE-AAC streams need an encoder ffmpeg lacks: a program run as
`<encoder> <aot> 0 <in.wav> <out.aac>` that writes ADTS with libfdk-aac. Without
--fdkaac the HE-AAC arrays of the existing vectors.h are kept.

The lossless streams encode the signals that test_decoder.c computes again, so
change both together.
"""
import argparse
import re
import subprocess
import tempfile
import wave
from array import array
from pathlib import Path

HEADER = Path(__file__).resolve().parent / "vectors.h"
RATE = 44100
ALAC_FRAMES = 4500  # a full packet of 4096 and a short one
NOISE_FRAMES = 300
BITEXACT = ["-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact"]


def triangle(i: int, period: int, step: int, offset: int) -> int:
    x = i % period
    return min(x, period - x) * step - offset


def left16(i: int) -> int:
    return triangle(i, 100, 320, 8000)


def right16(i: int) -> int:
    return triangle(i, 64, 250, 4000)


def noise(count: int) -> "list[int]":
    state = 1
    samples = []
    for _ in range(count):
        state = (state * 1103515245 + 12345) % 2 ** 32
        value = state >> 16
        samples.append(value - 65536 if value >= 32768 else value)
    return samples


def write_wav(path: Path, channels: int, width: int, samples: "list[int]") -> None:
    with wave.open(str(path), "wb") as out:
        out.setnchannels(channels)
        out.setsampwidth(width)
        out.setframerate(RATE)
        out.writeframes(b"".join(v.to_bytes(width, "little", signed=True)
                                 for v in samples))


def ffmpeg(*args: object) -> None:
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", *map(str, args)], check=True)


def sine_source(seconds: float) -> "list[str]":
    return ["-f", "lavfi", "-i",
            f"aevalsrc=0.5*sin(1000*2*PI*t)|0.25*sin(1500*2*PI*t):s={RATE}:d={seconds}:c=stereo"]


def build(work: Path, fdkaac: "str | None") -> "dict[str, bytes]":
    stereo = [v for i in range(ALAC_FRAMES) for v in (left16(i), right16(i))]
    write_wav(work / "s16.wav", 2, 2, stereo)
    write_wav(work / "s24.wav", 2, 3, [v for i in range(ALAC_FRAMES) for v in (
        left16(i) * 256 + i % 7, right16(i) * 256 + 255 - i % 5)])
    write_wav(work / "noise.wav", 2, 2, noise(NOISE_FRAMES * 2))
    write_wav(work / "mono.wav", 1, 2, [left16(i) for i in range(ALAC_FRAMES)])
    # Centre first, as in ALAC's surround layout: centre silent, then the pair.
    three = [v for i in range(ALAC_FRAMES) for v in (left16(i), right16(i), 0)]
    write_wav(work / "three.wav", 3, 2, three)
    # 7.1 has a second front pair, which ALAC stores ahead of this one.
    eight = [v for i in range(ALAC_FRAMES)
             for v in (left16(i), right16(i), 0, 0, 0, 0, 0, 0)]
    write_wav(work / "eight.wav", 8, 2, eight)

    alac = ["-c:a", "alac", "-sample_fmt", "s16p", *BITEXACT, "-movflags", "+faststart"]
    ffmpeg("-i", work / "s16.wav", *alac, work / "alac16.m4a")
    ffmpeg("-i", work / "noise.wav", "-c:a", "alac", "-sample_fmt", "s16p", *BITEXACT,
           work / "alac_moov_last.m4a")
    ffmpeg("-i", work / "s24.wav", "-c:a", "alac", "-sample_fmt", "s32p", *BITEXACT,
           "-movflags", "+faststart", work / "alac24.m4a")
    ffmpeg("-i", work / "noise.wav", *alac, work / "alac_noise.m4a")
    ffmpeg("-i", work / "mono.wav", *alac, work / "alac_mono.m4a")
    ffmpeg("-channel_layout", "3.0", "-i", work / "three.wav", *alac, work / "alac_3ch.m4a")
    ffmpeg("-channel_layout", "7.1(wide)", "-i", work / "eight.wav", *alac,
           work / "alac_8ch.m4a")

    ffmpeg(*sine_source(0.25), "-c:a", "aac", "-b:a", "128k", *BITEXACT, "-movflags",
           "+faststart", work / "aac_lc.m4a")
    ffmpeg(*sine_source(0.25), "-c:a", "aac", "-b:a", "128k", *BITEXACT, work / "aac_lc.aac")
    ffmpeg(*sine_source(0.25), "-ar", "22050", "-c:a", "aac", "-b:a", "64k", *BITEXACT,
           work / "aac_low.m4a")

    streams = ["alac16.m4a", "alac_moov_last.m4a", "alac24.m4a", "alac_noise.m4a",
               "alac_mono.m4a", "alac_3ch.m4a", "alac_8ch.m4a", "aac_lc.m4a", "aac_lc.aac",
               "aac_low.m4a"]
    arrays = {name.replace(".", "_"): (work / name).read_bytes() for name in streams}
    ffmpeg(*sine_source(0.5), "-c:a", "pcm_s16le", *BITEXACT, work / "he.wav")
    for aot, name in ((5, "he_v1_aac"), (29, "he_v2_aac")):
        if fdkaac:
            subprocess.run([fdkaac, str(aot), "0", work / "he.wav", work / name], check=True)
            arrays[name] = (work / name).read_bytes()
        else:
            arrays[name] = existing(name)
    return arrays


def existing(name: str) -> bytes:
    found = re.search(rf"{name}\[\] = \{{(.*?)\}};", HEADER.read_text(), re.S)
    return bytes(int(value) for value in found.group(1).split(",") if value.strip())


def array_text(name: str, data: bytes) -> str:
    rows = [",".join(str(b) for b in data[i:i + 24]) for i in range(0, len(data), 24)]
    body = ",\n    ".join(rows)
    return f"static const uint8_t {name}[] = {{\n    {body}}};\n"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--fdkaac", help="HE-AAC encoder, see above")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        arrays = build(Path(work), args.fdkaac)
    text = "".join(array_text(name, data) for name, data in arrays.items())
    HEADER.write_text("// Generated by make_vectors.py; do not edit.\n"
                      "#pragma once\n\n#include <stdint.h>\n\n" + text)
    print({name: len(data) for name, data in arrays.items()})


if __name__ == "__main__":
    main()
