"""Stereo DSF and DFF (DSDIFF) writers for a sine tone, and their header reader."""
import math
import struct
from pathlib import Path

CHANNELS = 2
# Half of full modulation, the DSD counterpart of the -6 dBFS PCM fixtures.
AMPLITUDE = 0.5
# One block is 10 ms: a whole number of periods for any multiple of 100 Hz.
BLOCKS_PER_SECOND = 100
DSF_BLOCK_BYTES = 4096
DSF_HEADER_BYTES = 28 + 52 + 12
BIT_REVERSED = bytes(int(f"{value:08b}"[::-1], 2) for value in range(256))


def modulate(rate: int, freq: int) -> bytes:
    """10 ms of one channel as 1-bit DSD, first sample in the most significant bit.

    Second-order sigma-delta modulator. The first pass only settles the
    integrators, so the second one can be repeated back to back.
    """
    samples = rate // BLOCKS_PER_SECOND
    signal = [AMPLITUDE * math.sin(2 * math.pi * freq * n / rate) for n in range(samples)]
    first = second = 0.0
    output = 1.0
    block = bytearray(samples // 8)
    for settle in (True, False):
        for n, value in enumerate(signal):
            first += value - output
            second += first - output
            output = 1.0 if second >= 0 else -1.0
            if not settle and output > 0:
                block[n >> 3] |= 0x80 >> (n & 7)
    return bytes(block)


def _channel_data(rate: int, seconds: int, freq: int) -> bytes:
    return modulate(rate, freq) * (BLOCKS_PER_SECOND * seconds)


def write_dsf(path: Path, rate: int, seconds: int, freq: int) -> None:
    """DSF: little-endian, LSB first, 4096-byte blocks alternating by channel."""
    data = _channel_data(rate, seconds, freq).translate(BIT_REVERSED)
    padded = data + bytes(-len(data) % DSF_BLOCK_BYTES)
    blocks = b"".join(
        padded[at:at + DSF_BLOCK_BYTES] * CHANNELS
        for at in range(0, len(padded), DSF_BLOCK_BYTES))
    header = struct.pack("<4sQQQ", b"DSD ", 28, DSF_HEADER_BYTES + len(blocks), 0)
    # version, raw DSD, stereo layout, channels, rate, 1 = LSB first
    fmt = struct.pack("<4sQIIIIIIQII", b"fmt ", 52, 1, 0, 2, CHANNELS, rate, 1,
                      len(data) * 8, DSF_BLOCK_BYTES, 0)
    path.write_bytes(header + fmt + struct.pack("<4sQ", b"data", 12 + len(blocks)) + blocks)


def _chunk(name: bytes, body: bytes) -> bytes:
    return struct.pack(">4sQ", name, len(body)) + body + bytes(len(body) & 1)


def write_dff(path: Path, rate: int, seconds: int, freq: int) -> None:
    """DSDIFF: big-endian, MSB first, channels interleaved byte by byte."""
    data = _channel_data(rate, seconds, freq)
    interleaved = bytearray(len(data) * CHANNELS)
    for channel in range(CHANNELS):
        interleaved[channel::CHANNELS] = data
    compression = b"not compressed"
    properties = (
        b"SND "
        + _chunk(b"FS  ", struct.pack(">I", rate))
        + _chunk(b"CHNL", struct.pack(">H", CHANNELS) + b"SLFTSRGT")
        + _chunk(b"CMPR", b"DSD " + bytes([len(compression)]) + compression + b"\0"))
    form = (
        b"DSD "
        + _chunk(b"FVER", struct.pack(">I", 0x01050000))
        + _chunk(b"PROP", properties)
        + _chunk(b"DSD ", bytes(interleaved)))
    path.write_bytes(_chunk(b"FRM8", form))


def read_info(path: Path) -> "tuple[int, int, int]":
    """(DSD rate, channels, DSD samples per channel) from a DSF or DFF header."""
    with open(path, "rb") as source:
        head = source.read(256)
    if head[:4] == b"DSD ":
        channels, rate = struct.unpack_from("<II", head, 52)
        frames = struct.unpack_from("<Q", head, 64)[0]
        return rate, channels, frames
    if head[:4] != b"FRM8":
        raise ValueError(f"{path.name} is neither DSF nor DFF")
    rate = struct.unpack_from(">I", head, head.index(b"FS  ") + 12)[0]
    channels = struct.unpack_from(">H", head, head.index(b"CHNL") + 12)[0]
    # The sound data chunk is the last "DSD " tag followed by its 8-byte size.
    data_at = head.index(b"DSD ", head.index(b"CMPR") + 16)
    size = struct.unpack_from(">Q", head, data_at + 4)[0]
    return rate, channels, size * 8 // channels
