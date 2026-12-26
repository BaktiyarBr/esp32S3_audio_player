"""Measures a fixture file. The generator records it, the verifier compares it."""
import hashlib
import json
import math
import subprocess
import sys
import zlib
from array import array
from pathlib import Path

import fixture_dsd

FULL_SCALE_S32 = 2.0 ** 31
TAG_KEYS = ("title", "artist", "album", "track")
AUDIO_FIELDS = ("sample_rate", "bit_depth", "channels", "frames", "duration")
RMS_DECIMALS = 4
# For decoders that report no bit depth, such as Monkey's Audio.
SAMPLE_FORMAT_BITS = {"s16": 16, "s16p": 16, "s32": 24, "s32p": 24}
DURATION_DECIMALS = 6


class ToolError(Exception):
    """An external program failed; the message is ready to print."""


def run(command: "list[str]") -> bytes:
    try:
        result = subprocess.run(command, capture_output=True, check=False)
    except OSError as error:
        raise ToolError(f"{command[0]} could not be run: {error}") from error
    if result.returncode != 0:
        lines = result.stderr.decode(errors="replace").strip().splitlines()
        reason = lines[-1] if lines else f"exit {result.returncode}"
        raise ToolError(f"{Path(command[0]).name} failed: {reason}")
    return result.stdout


def _probe(path: Path) -> "tuple[dict, dict[str, str]]":
    """The first audio stream and the tags, keys in lower case."""
    report = json.loads(run([
        "ffprobe", "-v", "error", "-of", "json", "-show_streams", "-show_format", str(path)]))
    streams = [s for s in report["streams"] if s["codec_type"] == "audio"]
    if not streams:
        raise ToolError(f"ffprobe found no audio in {path.name}")
    tags = {**streams[0].get("tags", {}), **report.get("format", {}).get("tags", {})}
    return streams[0], {key.lower(): value for key, value in tags.items()}


def decode_s32(path: Path) -> bytes:
    """The whole stream as interleaved little-endian 32-bit, left-aligned."""
    return run(["ffmpeg", "-nostdin", "-v", "error", "-i", str(path), "-map", "0:a:0",
                "-f", "s32le", "-c:a", "pcm_s32le", "-"])


def crc32_hex(*chunks: bytes) -> str:
    crc = 0
    for chunk in chunks:
        crc = zlib.crc32(chunk, crc)
    return f"{crc:08x}"


def _rms_dbfs(pcm: bytes, channels: int) -> "list[float]":
    samples = array("i", pcm)
    if sys.byteorder == "big":
        samples.byteswap()
    levels = []
    for channel in range(channels):
        own = samples[channel::channels]
        mean = sum(float(value) * value for value in own) / max(len(own), 1)
        level = 10 * math.log10(mean / FULL_SCALE_S32 ** 2) if mean else -200.0
        levels.append(round(level, RMS_DECIMALS))
    return levels


def _read_tags(tags: "dict[str, str]") -> "dict[str, str]":
    found = {key: tags.get(key, "") for key in TAG_KEYS}
    # Vorbis comments keep the track total in a field of its own.
    if "tracktotal" in tags and "/" not in found["track"]:
        found["track"] = f"{found['track']}/{tags['tracktotal']}"
    return found


def _bit_depth(stream: dict) -> int:
    return int(stream.get("bits_per_raw_sample") or stream.get("bits_per_sample")
               or SAMPLE_FORMAT_BITS.get(stream.get("sample_fmt", ""), 0))


def _measure_audio(path: Path, file_format: str, lossless: bool) -> dict:
    stream, tags = _probe(path)
    pcm = decode_s32(path)
    channels = int(stream["channels"])
    if file_format in ("dsf", "dff"):
        rate, channels, frames = fixture_dsd.read_info(path)
        bit_depth = 1
    else:
        rate = int(stream["sample_rate"])
        frames = len(pcm) // (4 * channels)
        bit_depth = _bit_depth(stream) if lossless else None
    fields = {"codec": stream["codec_name"], "sample_rate": rate, "bit_depth": bit_depth,
              "channels": channels, "frames": frames,
              "duration": round(frames / rate, DURATION_DECIMALS)}
    if lossless:
        fields["pcm_crc32_s32"] = crc32_hex(pcm)
    else:
        fields["rms_dbfs"] = _rms_dbfs(pcm, channels)
    fields["tags"] = _read_tags(tags)
    return fields


def _measure_corrupt(path: Path) -> dict:
    """Only what the header still says; a damaged stream has no frame count."""
    empty = dict.fromkeys(("codec",) + AUDIO_FIELDS)
    if path.stat().st_size == 0:
        return empty
    stream, _ = _probe(path)
    return {**empty, "codec": stream["codec_name"], "sample_rate": int(stream["sample_rate"]),
            "bit_depth": _bit_depth(stream), "channels": int(stream["channels"])}


def measure(path: Path, kind: str, file_format: str, lossless: bool) -> dict:
    data = path.read_bytes()
    common = {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
    if kind == "audio":
        return {**common, **_measure_audio(path, file_format, lossless)}
    if kind == "corrupt":
        return {**common, **_measure_corrupt(path)}
    return {**common, **dict.fromkeys(AUDIO_FIELDS)}
