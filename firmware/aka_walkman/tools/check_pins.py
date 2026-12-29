#!/usr/bin/env python3
"""Check a pin map header: no octal PSRAM pins, no GPIO with two names."""
import re
import sys
from typing import NamedTuple

PSRAM_GPIOS = frozenset({35, 36, 37})
# A PIN_ name and whatever it is set to, as a #define or an enum/constant.
ASSIGNMENT = re.compile(
    r"^[ \t]*#[ \t]*define[ \t]+(PIN_\w+)[ \t]+([^\n]+)|\b(PIN_\w+)\s*=(?!=)\s*([^,;}\n]+)",
    re.MULTILINE,
)
NUMBER = re.compile(r"\(?\s*(?:GPIO_NUM_)?(\d+)\s*\)?")
COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.DOTALL)


class Pin(NamedTuple):
    name: str
    gpio: int


def parse_pins(text: str) -> tuple[list[Pin], list[str]]:
    """Returns the pins and a problem for every value that is not a number.

    An alias or an expression could hide a reserved or doubled GPIO, so it is
    rejected instead of skipped.
    """
    pins, problems = [], []
    for match in ASSIGNMENT.finditer(COMMENT.sub(" ", text)):
        name = match[1] or match[3]
        value = (match[2] or match[4]).strip()
        number = NUMBER.fullmatch(value)
        if number:
            pins.append(Pin(name, int(number[1])))
        else:
            problems.append(f"{name} is set to '{value}', not a plain GPIO number")
    return pins, problems


def find_problems(pins: list[Pin]) -> list[str]:
    problems = []
    names_by_gpio: dict[int, list[str]] = {}
    for pin in pins:
        if pin.gpio in PSRAM_GPIOS:
            problems.append(f"{pin.name} uses GPIO{pin.gpio}, reserved by the octal PSRAM")
        names_by_gpio[pin.gpio] = names_by_gpio.get(pin.gpio, []) + [pin.name]
    for gpio, names in names_by_gpio.items():
        if len(names) > 1:
            problems.append(f"GPIO{gpio} is assigned to {' and '.join(names)}")
    return problems


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print("usage: check_pins.py <header>", file=sys.stderr)
        return 2
    try:
        with open(argv[1], encoding="utf-8") as header:
            pins, unreadable = parse_pins(header.read())
    except OSError as error:
        print(f"check_pins: cannot read {argv[1]}: {error}", file=sys.stderr)
        return 2
    if not pins and not unreadable:
        print(f"check_pins: no PIN_ assignments in {argv[1]}", file=sys.stderr)
        return 2
    problems = unreadable + find_problems(pins)
    for problem in problems:
        print(f"check_pins: {problem}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
