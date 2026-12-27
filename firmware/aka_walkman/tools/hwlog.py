#!/usr/bin/env python3
"""Serial half of hwlog.sh: reset the board, send console lines, print output.

Run through hwlog.sh, which holds the board lock.
"""
import os
import subprocess
import sys
import time
from typing import NamedTuple

import serial

BAUD = 115200
BOOT_MARKER = b"aka_walkman: boot ok"
BOOT_WAIT_S = 10.0
SEND_GAP_S = 1.0
RESET_PULSE_S = 0.1
SILENCE_BEFORE_FALLBACK_S = 2.0
READ_TIMEOUT_S = 0.05
WAIT_PREFIX = "@wait "
# A paused player goes into light sleep, after 60 s without input, and loses the
# first bytes it is sent. So a line that follows this much quiet is led by two
# empty lines, which the console answers with its prompt only. They go out before
# the line is due, which leaves its time unchanged.
SLEEPY_AFTER_S = 30.0
WAKE_LEADS_S = (0.4, 0.2)


class Send(NamedTuple):
    after_s: float  # seconds after the console becomes ready
    line: str
    wake: bool = False  # an empty line that hwlog adds, not one that was asked for


def plan_sends(lines: list[str]) -> tuple[Send, ...]:
    """Lines go out 1 s apart; "@wait N" only adds a pause of N seconds."""
    sends: tuple[Send, ...] = ()
    offset = 0.0
    last = 0.0  # when the line before this one goes out
    for line in lines:
        if line.startswith(WAIT_PREFIX):
            offset += float(line[len(WAIT_PREFIX):])
        else:
            if offset - last >= SLEEPY_AFTER_S:
                sends += tuple(Send(offset - lead, "", wake=True) for lead in WAKE_LEADS_S)
            sends += (Send(offset, line),)
            last = offset
            offset += SEND_GAP_S
    return sends


def open_port(port: str) -> serial.Serial:
    link = serial.Serial()
    link.port = port
    link.baudrate = BAUD
    link.timeout = READ_TIMEOUT_S
    # Keep EN and IO0 released while opening.
    link.dtr = False
    link.rts = False
    link.open()
    return link


def pulse_reset(link: serial.Serial) -> None:
    """CP2102N auto-reset circuit: RTS pulls EN low, DTR (released) is IO0."""
    link.dtr = False
    link.rts = True
    time.sleep(RESET_PULSE_S)
    link.reset_input_buffer()
    link.rts = False


def emit(data: bytes) -> None:
    sys.stdout.buffer.write(data)
    sys.stdout.buffer.flush()


def reset_board(port: str) -> tuple[serial.Serial, float, bytes]:
    """Returns the open port, the reset time and the first output."""
    link = open_port(port)
    pulse_reset(link)
    started = time.monotonic()
    while time.monotonic() - started < SILENCE_BEFORE_FALLBACK_S:
        data = link.read(link.in_waiting or 1)
        if data:
            return link, started, data

    print("hwlog: no output after RTS reset, resetting with esptool", file=sys.stderr)
    link.close()
    subprocess.run(
        [sys.executable, "-m", "esptool", "--port", port, "--after", "hard-reset", "chip-id"],
        check=True,
        stdout=sys.stderr,
    )
    return open_port(port), time.monotonic(), b""


def capture(port: str, seconds: float, sends: tuple[Send, ...]) -> None:
    link, started, data = reset_board(port)
    deadline = started + seconds
    recent = b""
    ready_at = None
    sent = 0
    with link:
        while True:
            if data:
                emit(data)
            now = time.monotonic()
            if ready_at is None:
                recent = (recent + data)[-4096:]
                if BOOT_MARKER in recent:
                    ready_at = now
                elif now - started >= BOOT_WAIT_S:
                    print("hwlog: no 'boot ok' within 10 s", file=sys.stderr)
                    ready_at = now
            if ready_at is not None and sent < len(sends) and now >= ready_at + sends[sent].after_s:
                # surrogateescape: send non-UTF-8 argument bytes as they were given.
                link.write(sends[sent].line.encode(errors="surrogateescape") + b"\n")
                sent += 1
            if now >= deadline:
                break
            data = link.read(link.in_waiting or 1)
    unsent = sum(not send.wake for send in sends[sent:])
    if unsent:
        print(f"hwlog: time ran out, {unsent} console line(s) not sent", file=sys.stderr)


def main(argv: list[str]) -> int:
    if len(argv) < 3:
        print("usage: hwlog.py <port> <seconds> [console line ...]", file=sys.stderr)
        return 2
    try:
        sends = plan_sends(argv[3:])
        seconds = float(argv[2])
    except ValueError as error:
        print(f"hwlog: bad number: {error}", file=sys.stderr)
        return 2
    try:
        capture(argv[1], seconds, sends)
    except BrokenPipeError:
        # The reader went away, e.g. "| head". Send what is still buffered to
        # /dev/null, or the flush at exit fails again and Python exits 120.
        devnull = os.open(os.devnull, os.O_WRONLY)
        os.dup2(devnull, sys.stdout.fileno())
        os.dup2(devnull, sys.stderr.fileno())
    except (serial.SerialException, OSError, subprocess.CalledProcessError) as error:
        print(f"hwlog: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
