#!/usr/bin/env python3
"""Draws the built-in animation, a bouncing ball: make_default.py ../animation.1bpp"""
import sys

from PIL import Image, ImageDraw

WIDTH, HEIGHT = 84, 48
FRAMES = 20
RADIUS = 7
FLOOR_Y = 45
DROP = 28


def frame(index):
    phase = 2 * index / FRAMES - 1  # -1..1, on the floor at both ends
    centre_y = FLOOR_Y - 1 - RADIUS - round(DROP * (1 - phase * phase))
    image = Image.new("1", (WIDTH, HEIGHT), 0)
    draw = ImageDraw.Draw(image)
    draw.line((0, FLOOR_Y, WIDTH - 1, FLOOR_Y), fill=1)
    centre_x = WIDTH // 2
    draw.ellipse((centre_x - RADIUS, centre_y - RADIUS, centre_x + RADIUS, centre_y + RADIUS),
                 fill=1)
    return image.tobytes()


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with open(sys.argv[1], "wb") as out:
        out.write(b"".join(frame(index) for index in range(FRAMES)))


if __name__ == "__main__":
    main()
