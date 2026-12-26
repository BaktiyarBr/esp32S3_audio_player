"""Synthetic PCM, WAV files and the cover picture for the fixture pack."""
import math
import sys
import wave
from array import array
from pathlib import Path

LEVEL_DBFS = -6.0
CHANNELS = 2
# Every tone here is a multiple of 100 Hz and every rate a multiple of 100,
# so 10 ms of signal repeats exactly.
PERIODS_PER_SECOND = 100
COVER_SIZE = 300


def _pack(samples: "list[int]", bits: int) -> bytes:
    """Little-endian signed PCM, 16 or 24 bits per sample."""
    if bits == 16:
        packed = array("h", samples)
        if sys.byteorder == "big":
            packed.byteswap()
        return packed.tobytes()
    return b"".join(value.to_bytes(3, "little", signed=True) for value in samples)


def tone(freqs: "tuple[int, int]", rate: int, bits: int, frames: int, start: int = 0) -> bytes:
    """Interleaved stereo sines at LEVEL_DBFS, `start` frames into the signal."""
    period = rate // PERIODS_PER_SECOND
    peak = 10 ** (LEVEL_DBFS / 20) * (2 ** (bits - 1) - 1)
    block = _pack(
        [round(peak * math.sin(2 * math.pi * freq * n / rate))
         for n in range(period) for freq in freqs],
        bits)
    frame_size = CHANNELS * bits // 8
    skip = (start % period) * frame_size
    wanted = frames * frame_size
    repeats = (skip + wanted) // len(block) + 1
    return (block * repeats)[skip:skip + wanted]


def write_wav(path: Path, pcm: bytes, rate: int, bits: int) -> None:
    with wave.open(str(path), "wb") as out:
        out.setnchannels(CHANNELS)
        out.setsampwidth(bits // 8)
        out.setframerate(rate)
        out.writeframes(pcm)


def _cover_pixel(x: int, y: int) -> "tuple[int, int, int]":
    """A gradient with a dark disc and a white square: readable even at 32x32."""
    middle = COVER_SIZE // 2
    if (x - middle) ** 2 + (y - middle) ** 2 < (COVER_SIZE // 4) ** 2:
        return (20, 20, 60)
    if x < COVER_SIZE // 5 and y < COVER_SIZE // 5:
        return (255, 255, 255)
    return (x * 255 // COVER_SIZE, y * 255 // COVER_SIZE, 160)


def write_cover_ppm(path: Path) -> None:
    pixels = bytes(channel
                   for y in range(COVER_SIZE) for x in range(COVER_SIZE)
                   for channel in _cover_pixel(x, y))
    path.write_bytes(f"P6\n{COVER_SIZE} {COVER_SIZE}\n255\n".encode() + pixels)
