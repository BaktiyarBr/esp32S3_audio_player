#!/usr/bin/env python3
"""Reference cover thumbnail: the 32x32 1-bit bitmap and its CRC-32.

  dither_ref.py <image> [-o <bitmap file>]

The same arithmetic as components/aka_tags (aka_thumb.c, aka_jpeg.c,
aka_png.c). A JPEG is decoded by djpeg (libjpeg) to its brightness channel at
the same reduced size as the firmware uses, so the pixels are identical. A PNG
is decoded here. A set bit is a dark pixel; 4 bytes a row, leftmost pixel in
the highest bit. Only the standard library, so the ESP-IDF Python runs it too.

Prints "bitmap=<256 hex digits>" and "crc32=<8 hex digits>".
Exit codes: 0 done, 1 not a usable picture, 2 bad arguments, 3 no djpeg.
"""
import argparse
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

SIDE = 32
THRESHOLD = 128
WHITE = 255
SCALED_LONG_SIDE_MIN = 64
JPEG_SCALES = (8, 4, 2)
EXIT_BAD_IMAGE = 1
EXIT_NO_TOOL = 3
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
# Samples a pixel of each PNG color type.
PNG_CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
# x, y, x step, y step of the Adam7 passes.
ADAM7 = ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2),
         (0, 1, 1, 2))


def jpeg_scale(width: int, height: int) -> int:
    """The largest reduction that keeps enough pixels to average."""
    longer, shorter = max(width, height), min(width, height)
    for scale in JPEG_SCALES:
        if -(-longer // scale) >= SCALED_LONG_SIDE_MIN and shorter >= scale:
            return scale
    return 1


def luma(red: int, green: int, blue: int) -> int:
    return (19595 * red + 38470 * green + 7471 * blue + 32768) >> 16


def over_white(gray: int, alpha: int) -> int:
    return (gray * alpha + WHITE * (WHITE - alpha) + 127) // WHITE


class NoTool(Exception):
    """djpeg is not installed."""


def jpeg_size(data: bytes) -> "tuple[int, int]":
    """Width and height from the frame header."""
    pos = 2
    while pos + 9 <= len(data) and data[pos] == 0xFF:
        marker = data[pos + 1]
        if marker == 0xFF:  # a fill byte
            pos += 1
        elif marker in (0xC0, 0xC1, 0xC2):
            height, width = struct.unpack(">HH", data[pos + 5:pos + 9])
            return width, height
        else:
            pos += 2 + struct.unpack(">H", data[pos + 2:pos + 4])[0]
    raise ValueError("no baseline or progressive JPEG frame header")


def load_jpeg(path: Path, data: bytes) -> "tuple[int, int, bytes]":
    if not shutil.which("djpeg"):
        raise NoTool
    scale = jpeg_scale(*jpeg_size(data))
    result = subprocess.run(
        ["djpeg", "-grayscale", "-dct", "int", "-scale", f"1/{scale}", "-pnm", str(path)],
        capture_output=True, check=False)
    if result.returncode != 0:
        raise ValueError(f"djpeg: {result.stderr.decode(errors='replace').strip()}")
    _, size, _, pixels = result.stdout.split(b"\n", 3)
    width, height = (int(part) for part in size.split())
    return width, height, pixels


def png_chunks(data: bytes) -> "dict[bytes, bytes]":
    """Each chunk type with its bytes; the IDAT chunks joined."""
    chunks: "dict[bytes, list[bytes]]" = {}
    pos = len(PNG_SIGNATURE)
    while pos + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        chunks.setdefault(kind, []).append(data[pos + 8:pos + 8 + length])
        pos += 12 + length
    return {kind: b"".join(parts) for kind, parts in chunks.items()}


def paeth(left: int, up: int, corner: int) -> int:
    estimate = left + up - corner
    return min((left, up, corner), key=lambda value: abs(estimate - value))


def unfilter(kind: int, line: bytearray, previous: bytes, pixel: int) -> bytearray:
    """Undoes a PNG line filter in place."""
    if kind > 4:
        raise ValueError(f"bad PNG filter {kind}")
    for i in range(len(line) if kind else 0):
        left = line[i - pixel] if i >= pixel else 0
        corner = previous[i - pixel] if i >= pixel else 0
        add = (left if kind == 1 else previous[i] if kind == 2
               else (left + previous[i]) // 2 if kind == 3 else paeth(left, previous[i], corner))
        line[i] = (line[i] + add) & 0xFF
    return line


def samples(line: bytes, depth: int, count: int) -> "list[int]":
    """The first `count` samples of a line."""
    if depth == 8:
        return list(line[:count])
    if depth == 16:
        return list(struct.unpack(f">{count}H", line[:2 * count]))
    mask = (1 << depth) - 1
    return [(line[i * depth // 8] >> (8 - depth - i * depth % 8)) & mask for i in range(count)]


def pixel_gray(values: "list[int]", color: int, depth: int, palette: bytes,
               transparency: bytes) -> int:
    """One pixel as brightness; transparency shows white."""
    def to_byte(value: int) -> int:
        return value >> 8 if depth == 16 else value * WHITE // ((1 << depth) - 1)

    if color == 3:
        index = values[0]
        red, green, blue = (palette[3 * index:3 * index + 3] + b"\0\0\0")[:3]
        alpha = transparency[index] if index < len(transparency) else WHITE
        return over_white(luma(red, green, blue), alpha)
    if color in (0, 2) and transparency:
        key = struct.unpack(f">{len(transparency) // 2}H", transparency)
        if tuple(values) == key:
            return WHITE
    if color in (0, 4):
        gray = to_byte(values[0])
    else:
        gray = luma(*(to_byte(value) for value in values[:3]))
    return over_white(gray, to_byte(values[-1])) if color in (4, 6) else gray


def load_png(data: bytes) -> "tuple[int, int, bytes]":
    chunks = png_chunks(data)
    width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", chunks[b"IHDR"])
    if color not in PNG_CHANNELS or depth not in (1, 2, 4, 8, 16) or width == 0 or height == 0:
        raise ValueError("unsupported PNG header")
    channels = PNG_CHANNELS[color]
    pixel = (channels * depth + 7) // 8
    raw = zlib.decompress(chunks[b"IDAT"])
    palette, transparency = chunks.get(b"PLTE", b""), chunks.get(b"tRNS", b"")
    gray = bytearray(width * height)
    pos = 0
    for x0, y0, step_x, step_y in ADAM7 if interlace else ((0, 0, 1, 1),):
        columns = range(x0, width, step_x)
        length = (len(columns) * channels * depth + 7) // 8
        previous = bytes(length)
        for y in range(y0, height, step_y) if columns else ():
            if pos + 1 + length > len(raw):
                raise ValueError("PNG data ends early")
            line = unfilter(raw[pos], bytearray(raw[pos + 1:pos + 1 + length]), previous, pixel)
            pos += 1 + length
            previous = line
            values = samples(line, depth, len(columns) * channels)
            for i, x in enumerate(columns):
                gray[y * width + x] = pixel_gray(values[i * channels:(i + 1) * channels], color,
                                                 depth, palette, transparency)
    return width, height, bytes(gray)


def load_gray(path: Path) -> "tuple[int, int, bytes]":
    """Width, height and one brightness byte a pixel, as the firmware sees it."""
    data = path.read_bytes()
    if data.startswith(b"\xff\xd8"):
        return load_jpeg(path, data)
    if data.startswith(PNG_SIGNATURE):
        return load_png(data)
    raise ValueError("not a JPEG or PNG")


def reduced_size(width: int, height: int) -> "tuple[int, int]":
    """The picture inside 32x32, aspect kept."""
    def scaled(shorter: int, longer: int) -> int:
        return max(1, (shorter * SIDE + longer // 2) // longer)

    return (SIDE if width >= height else scaled(width, height),
            SIDE if height >= width else scaled(height, width))


def spans(size: int, out: int) -> "list[tuple[tuple[int, int], ...]]":
    """For each source pixel, the (target pixel, weight) pairs it covers."""
    result = []
    for index in range(size):
        low, high = index * out, (index + 1) * out
        targets = range(low // size, (high - 1) // size + 1)
        result.append(tuple((t, min(high, (t + 1) * size) - max(low, t * size))
                            for t in targets))
    return result


def area_average(width: int, height: int, gray: bytes) -> "list[list[int]]":
    out_width, out_height = reduced_size(width, height)
    columns = spans(width, out_width)
    sums = [[0] * out_width for _ in range(out_height)]
    for y, row_targets in enumerate(spans(height, out_height)):
        line = [0] * out_width
        for value, column_targets in zip(gray[y * width:(y + 1) * width], columns):
            for target, weight in column_targets:
                line[target] += value * weight
        for target, weight in row_targets:
            sums[target] = [total + part * weight for total, part in zip(sums[target], line)]
    area = width * height
    return [[(total + area // 2) // area for total in row] for row in sums]


def floyd_steinberg(picture: "list[list[int]]") -> "list[list[bool]]":
    """Serpentine scan; errors in sixteenths. True is a black pixel."""
    width = len(picture[0])
    carried = [0] * width
    result = []
    for y, row in enumerate(picture):
        step = 1 if y % 2 == 0 else -1
        order = range(width) if step > 0 else range(width - 1, -1, -1)
        below = [0] * width
        black = [False] * width
        ahead = 0
        for x in order:
            value = row[x] + ((carried[x] + ahead + 8) >> 4)
            black[x] = value < THRESHOLD
            error = value - (0 if black[x] else WHITE)
            ahead = error * 7
            for column, weight in ((x - step, 3), (x, 5), (x + step, 1)):
                if 0 <= column < width:
                    below[column] += error * weight
        carried = below
        result.append(black)
    return result


def pack(black: "list[list[bool]]") -> bytes:
    """Centres the picture on a black 32x32 and packs it to 128 bytes."""
    height, width = len(black), len(black[0])
    left, top = (SIDE - width) // 2, (SIDE - height) // 2
    rows = [[True] * SIDE for _ in range(SIDE)]
    for y in range(height):
        rows[top + y][left:left + width] = black[y]
    return bytes(sum(0x80 >> bit for bit in range(8) if row[start + bit])
                 for row in rows for start in range(0, SIDE, 8))


def thumbnail(path: Path) -> bytes:
    return pack(floyd_steinberg(area_average(*load_gray(path))))


def main(argv: "list[str]") -> int:
    parser = argparse.ArgumentParser(description="Reference 32x32 1-bit cover thumbnail.")
    parser.add_argument("image", type=Path, help="a JPEG or PNG file")
    parser.add_argument("-o", "--out", type=Path, help="write the 128 bytes to this file")
    args = parser.parse_args(argv)
    try:
        bitmap = thumbnail(args.image)
        if args.out:
            args.out.write_bytes(bitmap)
    except NoTool:
        print("error: djpeg (libjpeg-turbo) not found", file=sys.stderr)
        return EXIT_NO_TOOL
    except (OSError, ValueError, KeyError, struct.error, zlib.error) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_BAD_IMAGE
    print(f"bitmap={bitmap.hex()}")
    print(f"crc32={zlib.crc32(bitmap):08x}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
