#!/usr/bin/env python3
"""Converts any GIF to full-screen frames for aka_lcd_bitmap().

    convert_gif.py in.gif ../local/animation.1bpp

Each frame fills the 84 x 48 display; what does not fit is cut off evenly. Dark
pixels become 1 (dark on the LCD), transparent ones stay light. Silhouettes and
other high-contrast pictures work best. Needs Pillow. The player shows
10 frames a second (FRAME_MS in aka_screen_animation.c), so frames are repeated
or left out to keep the GIF's speed.
"""
import sys
from pathlib import Path

from PIL import Image, ImageOps, ImageSequence

SIZE = (84, 48)
THRESHOLD = 128
FRAME_MS = 100
DEFAULT_DURATION_MS = 100  # of a GIF frame that does not say


def pack(frame):
    rgba = frame.convert("RGBA")
    on_white = Image.alpha_composite(Image.new("RGBA", rgba.size, "white"), rgba)
    fitted = ImageOps.fit(on_white.convert("L"), SIZE, Image.Resampling.LANCZOS)
    dark = fitted.point(lambda level: 255 if level < THRESHOLD else 0)
    return dark.convert("1", dither=Image.Dither.NONE).tobytes()


def resample(frames, durations):
    """The frame on show at every FRAME_MS of the GIF's own time."""
    shown = []
    end_ms = 0
    for frame, duration in zip(frames, durations):
        end_ms += duration
        while len(shown) * FRAME_MS < end_ms:
            shown.append(frame)
    return shown


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    frames = []
    durations = []
    with Image.open(sys.argv[1]) as gif:
        for frame in ImageSequence.Iterator(gif):
            frames.append(pack(frame))
            durations.append(frame.info.get("duration") or DEFAULT_DURATION_MS)
    shown = resample(frames, durations)
    out = Path(sys.argv[2])
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(b"".join(shown))
    print(f"{len(shown)} frames, {out.stat().st_size} bytes")


if __name__ == "__main__":
    main()
