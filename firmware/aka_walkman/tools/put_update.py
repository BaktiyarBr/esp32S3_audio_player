#!/usr/bin/env python3
"""TEST BUILDS ONLY: put a signed update on the card over the serial console.

For a board whose card cannot be taken to a computer. The firmware must be
built with CONFIG_AKA_OTA_SERIAL_PUT=y and be running. Takes the board lock,
like hwlog.sh.

    put_update.py stat              what is in /update on the card
    put_update.py put <signed.bin>  send <signed.bin> and its .sig
    put_update.py rm                remove the files this tool put there

It remembers what it sent in a state file and never overwrites or removes a
file with other content.
"""
import argparse
import contextlib
import fcntl
import json
import os
import re
import subprocess
import sys
import time
import zlib
from typing import NamedTuple

BOARD_PORT = "/dev/ttyUSB0"
PIECE = 4096
BAUD = 115200
READ_TIMEOUT_S = 0.05
NAMES = ("bin", "sig", "bin.done", "sig.done")
MAX_BYTES = {"bin": 4 * 1024 * 1024, "sig": 256}
LINE_TIMEOUT_S = 30.0
HELLO_TRIES = 5
HELLO_TIMEOUT_S = 4.0
LOCK_TIMEOUT_S = 120.0
LOCK_POLL_S = 0.5
RESULT = re.compile(r"(?:^|> )(OK|ERR .*)$")
FILE_LINE = re.compile(r"ota: file (\S+) (?:absent|bytes=(\d+) crc=([0-9a-f]{8}))")


class PutError(Exception):
    pass


class CardFile(NamedTuple):
    bytes: int
    crc: str


def ours(found: CardFile, name: str, state: dict) -> bool:
    """Whether the file on the card is one this tool sent, or the start of one."""
    if found.crc in state["sent"]:
        return True
    return found.crc in state["pending"].get(name, {}).get(str(found.bytes), [])


def with_starts(known: dict, data: bytes) -> dict[str, list[str]]:
    """`known` plus the CRC by length of every whole-piece start of `data`: what
    sends that the board never finished can have left."""
    new = {str(end): f"{zlib.crc32(data[:end]):08x}" for end in range(0, len(data), PIECE)}
    return {**known, **{end: sorted({*known.get(end, []), crc}) for end, crc in new.items()}}


def load_state(path: str) -> dict:
    try:
        with open(path, encoding="ascii") as source:
            return json.load(source)
    except FileNotFoundError:
        return {"sent": [], "pending": {}}


def save_state(path: str, state: dict) -> None:
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "w", encoding="ascii") as out:
        json.dump(state, out)


def open_running(port: str):
    """Opens the port without resetting the board: with DTR and RTS both
    asserted, as the kernel opens them, the reset circuit leaves EN alone."""
    import serial  # pyserial comes with ESP-IDF: load export.sh first

    link = serial.Serial()
    link.port = port
    link.baudrate = BAUD
    link.timeout = READ_TIMEOUT_S
    link.dtr = True
    link.rts = True
    link.open()
    return link


class Console:
    def __init__(self, link) -> None:
        self.link = link
        self.buffer = b""

    def send(self, line: str) -> None:
        # A bare LF: a CR LF would leave a byte to be read as data.
        self.link.write(line.encode("ascii") + b"\n")

    def line(self, timeout: float) -> str | None:
        deadline = time.monotonic() + timeout
        while b"\n" not in self.buffer:
            if time.monotonic() >= deadline:
                return None
            self.buffer += self.link.read(self.link.in_waiting or 1)
        raw, self.buffer = self.buffer.split(b"\n", 1)
        return raw.decode("utf-8", errors="replace").strip()

    def until(self, wanted: str, timeout: float = LINE_TIMEOUT_S) -> list[str]:
        """Lines up to one holding `wanted`. An ERR result ends it at once."""
        seen: list[str] = []
        while True:
            text = self.line(timeout)
            if text is None:
                raise PutError(f"no '{wanted}' from the board")
            seen.append(text)
            result = RESULT.search(text)
            if result and result.group(1).startswith("ERR "):
                raise PutError(result.group(1))
            if wanted == "OK" and result:
                return seen
            if wanted != "OK" and wanted in text:
                return seen

    def hello(self) -> str:
        for _ in range(HELLO_TRIES):
            self.send("version")
            try:
                lines = self.until("version: fw=", HELLO_TIMEOUT_S)
                self.until("OK", HELLO_TIMEOUT_S)
                return lines[-1]
            except PutError:
                continue
        raise PutError("the board does not answer on the console")

    def stat(self) -> dict[str, CardFile]:
        self.send("ota put stat")
        found = {}
        for text in self.until("OK"):
            match = FILE_LINE.search(text)
            if match and match.group(2) is not None:
                found[match.group(1)] = CardFile(int(match.group(2)), match.group(3))
        return found


def send_file(console: Console, name: str, data: bytes, old: CardFile | None) -> None:
    command = f"ota put {name} {len(data)} {zlib.crc32(data):08x}"
    console.send(command + (f" {old.crc}" if old else ""))
    started = time.monotonic()
    for done in range(0, len(data), PIECE):
        console.until(f"ota: put ready {done}")
        console.link.write(data[done:done + PIECE])
    console.until("OK")
    print(f"put_update: {name} {len(data)} bytes in {time.monotonic() - started:.0f} s")


def require_ours(found: dict[str, CardFile], state: dict) -> None:
    for name, card_file in found.items():
        if not ours(card_file, name, state):
            raise PutError(f"the card holds an /update {name} file that this tool did not "
                           "put there: leaving everything alone")


def put(console: Console, image_path: str, state_path: str) -> None:
    stem = os.path.splitext(image_path)[0]
    files = {}
    for name, path in (("bin", image_path), ("sig", stem + ".sig")):
        with open(path, "rb") as source:
            files[name] = source.read()
        if not 0 < len(files[name]) <= MAX_BYTES[name]:
            raise PutError(f"{path}: {len(files[name])} bytes is outside the limit")
    state = load_state(state_path)
    found = console.stat()
    require_ours(found, state)
    for name, data in files.items():
        state = {"sent": sorted(set(state["sent"]) | {f"{zlib.crc32(data):08x}"}),
                 "pending": {**state["pending"],
                             name: with_starts(state["pending"].get(name, {}), data)}}
        save_state(state_path, state)
        send_file(console, name, data, found.get(name))
        # Whole on the card: from here on only its CRC makes a file ours.
        state = {**state,
                 "pending": {k: v for k, v in state["pending"].items() if k != name}}
        save_state(state_path, state)


def remove(console: Console, state_path: str) -> None:
    state = load_state(state_path)
    for name, card_file in console.stat().items():
        if not ours(card_file, name, state):
            print(f"put_update: {name} is not ours, left alone")
            continue
        console.send(f"ota put rm {name} {card_file.crc}")
        console.until("OK")
        print(f"put_update: removed {name}")


def take_lock(project_dir: str):
    """The lock of hwlog.sh, so that nothing else talks to the board meanwhile."""
    common = subprocess.run(
        ["git", "-C", project_dir, "rev-parse", "--path-format=absolute", "--git-common-dir"],
        check=True, capture_output=True, text=True).stdout.strip()
    lock = open(os.path.join(common, "aka_walkman_ttyUSB0.lock"), "a", encoding="ascii")
    deadline = time.monotonic() + LOCK_TIMEOUT_S
    while True:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            return lock
        except BlockingIOError:
            if time.monotonic() >= deadline:
                lock.close()
                raise PutError("LOCK_TIMEOUT") from None
            time.sleep(LOCK_POLL_S)


def main(argv: list[str]) -> int:
    tools = os.path.dirname(os.path.abspath(__file__))
    project = os.path.dirname(tools)
    parser = argparse.ArgumentParser(description="Put an update on the card (test builds).")
    parser.add_argument("action", choices=("stat", "put", "rm"))
    parser.add_argument("image", nargs="?", help="the signed .bin, for put")
    parser.add_argument("--port", default=BOARD_PORT)
    parser.add_argument("--state", default=os.path.join(project, "..", "..", ".job",
                                                        "put_state.json"))
    args = parser.parse_args(argv)
    if (args.action == "put") != (args.image is not None):
        parser.error("put takes the signed .bin; stat and rm take nothing")
    try:
        # The lock is the board's; another port is not the board.
        lock = take_lock(project) if args.port == BOARD_PORT else contextlib.nullcontext()
        with lock, open_running(args.port) as link:
            console = Console(link)
            print(f"put_update: {console.hello()}")
            if args.action == "put":
                put(console, args.image, args.state)
            elif args.action == "rm":
                remove(console, args.state)
            else:
                files = console.stat()
                for name in NAMES:
                    found = files.get(name)
                    print(f"put_update: {name}: "
                          + (f"{found.bytes} bytes crc={found.crc}" if found else "absent"))
    except (PutError, OSError, ImportError, subprocess.CalledProcessError, ValueError) as error:
        print(f"put_update: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
