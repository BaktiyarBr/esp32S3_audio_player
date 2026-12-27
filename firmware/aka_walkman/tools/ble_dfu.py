#!/usr/bin/env python3
"""Update the player's firmware over Bluetooth LE (docs/ble.md).

    ble_dfu.py <address> <aka_walkman.bin> <aka_walkman.sig>

The two files are the ones tools/sign_image.py writes. The computer must be
paired with the player first (docs/ble.md). Needs the Python package `bleak`.
"""
import argparse
import asyncio
import binascii
import contextlib
import hashlib
import struct
import sys
import time
from collections.abc import Callable
from contextlib import AbstractAsyncContextManager
from typing import Protocol

SERVICE_UUID = "7d2a0001-5c1e-4b8a-9f3e-a1c4b0e2d5f6"
CONTROL_UUID = "7d2a0002-5c1e-4b8a-9f3e-a1c4b0e2d5f6"
DATA_UUID = "7d2a0003-5c1e-4b8a-9f3e-a1c4b0e2d5f6"

CHUNK_BYTES = 240
WINDOW_BYTES = 32 * CHUNK_BYTES  # sent and not yet acknowledged
STALL_SECONDS = 3.0              # nothing heard: go back to the last ACK
GIVE_UP_STALLS = 10
RESUME_SECONDS = 60.0            # the player keeps a partial image this long
RETRY_SECONDS = 2.0              # between two tries to connect again
ANSWER_SECONDS = 10.0
INSTALL_SECONDS = 120.0

SIG_BYTES = 124
SIG_MAGIC = b"AKSG"
SIG_HEADER = struct.Struct("<4sHH16s32sI")
VERSION_BYTES = 32

OP_START, OP_ABORT, OP_FINISH = 1, 2, 3
READY, ACK, RESEND, INSTALLING, DONE, ERROR, ABORTED = 1, 2, 3, 4, 5, 6, 7
STATUS = struct.Struct("<BBI")
ERRORS = {
    1: "bad command",
    2: "no update was started",
    3: "another update is running",
    4: "the player has no memory for the image",
    5: "signature invalid",
    6: "board mismatch",
    7: "version not newer",
    8: "size mismatch",
    9: "image too large",
    10: "what arrived is not the file (SHA-256)",
    11: "flash error",
    12: "running image not confirmed yet, wait 30 s",
    13: "timed out",
    14: "signature missing",
    15: "update failed",
}


class UpdateError(Exception):
    """The update cannot go on."""


class Disconnected(Exception):
    """The link dropped; the transfer can be resumed."""


def crc16(data: bytes) -> int:
    """CRC-16/CCITT-FALSE."""
    return binascii.crc_hqx(data, 0xFFFF)


def sig_version(sig: bytes, image: bytes) -> str:
    if len(sig) != SIG_BYTES:
        raise UpdateError(f"the .sig file is {len(sig)} bytes, not {SIG_BYTES}")
    magic, _, _, _, version, size = SIG_HEADER.unpack_from(sig)
    if magic != SIG_MAGIC:
        raise UpdateError("not a .sig file of tools/sign_image.py")
    if size != len(image):
        raise UpdateError("the .sig file belongs to another image")
    return version.split(b"\0")[0].decode("ascii")


def start_packet(image: bytes, sig: bytes) -> bytes:
    version = sig_version(sig, image).encode("ascii")
    return (struct.pack("<BI", OP_START, len(image)) + hashlib.sha256(image).digest()
            + version.ljust(VERSION_BYTES, b"\0") + sig)


def data_packet(image: bytes, offset: int) -> bytes:
    at = struct.pack("<I", offset)
    data = image[offset:offset + CHUNK_BYTES]
    return at + struct.pack("<H", crc16(at + data)) + data


Status = tuple[int, int, int]  # kind, code, offset
Report = Callable[[str, int], None]


class Link(Protocol):
    """One connection to the player's update service."""

    async def control(self, data: bytes) -> None: ...

    async def data(self, data: bytes) -> None: ...

    async def status(self, seconds: float) -> Status | None: ...


Connect = Callable[[], AbstractAsyncContextManager[Link]]


class Transfer:
    """How far the sender is and how far the player is."""

    def __init__(self, image: bytes):
        self.image = image
        self.next = 0
        self.acked = 0

    def complete(self) -> bool:
        return self.acked >= len(self.image)

    def next_chunk(self) -> bytes | None:
        if self.next >= len(self.image) or self.next - self.acked >= WINDOW_BYTES:
            return None
        packet = data_packet(self.image, self.next)
        self.next += min(CHUNK_BYTES, len(self.image) - self.next)
        return packet

    def on_status(self, kind: int, code: int, offset: int) -> None:
        if kind == ERROR:
            raise UpdateError(ERRORS.get(code, f"error {code}"))
        if kind in (READY, RESEND):
            self.next = self.acked = offset
        elif kind == ACK:
            self.acked = offset
            self.next = max(self.next, offset)

    def stalled(self) -> None:
        self.next = self.acked


async def answer(link: Link, wanted: tuple[int, ...], seconds: float) -> Status:
    """The next status of one of the `wanted` kinds; errors raise."""
    end = time.monotonic() + seconds
    while (left := end - time.monotonic()) > 0:
        status = await link.status(left)
        if status is None:
            break
        if status[0] == ERROR:
            raise UpdateError(ERRORS.get(status[1], f"error {status[1]}"))
        if status[0] in wanted:
            return status
    raise UpdateError("the player does not answer")


async def send_image(link: Link, transfer: Transfer, report: Report) -> None:
    stalls = 0
    while not transfer.complete():
        while (status := await link.status(0)) is not None:
            transfer.on_status(*status)
        packet = transfer.next_chunk()
        if packet is not None:
            await link.data(packet)
            continue
        if transfer.complete():
            break
        status = await link.status(STALL_SECONDS)
        if status is None:
            stalls += 1
            if stalls > GIVE_UP_STALLS:
                raise UpdateError("the transfer does not move")
            transfer.stalled()
        else:
            before = transfer.acked
            transfer.on_status(*status)
            stalls = 0 if transfer.acked > before else stalls
            report("Sending", transfer.acked * 100 // len(transfer.image))


async def upload(link: Link, transfer: Transfer, sig: bytes, report: Report) -> None:
    """One connection's worth: start or resume, send, finish, wait."""
    image = transfer.image
    await link.control(start_packet(image, sig))
    transfer.on_status(*await answer(link, (READY,), ANSWER_SECONDS))
    if transfer.next:
        report("Resuming at", transfer.next * 100 // len(image))
    while True:
        await send_image(link, transfer, report)
        await link.control(bytes([OP_FINISH]))
        status = await answer(link, (INSTALLING, DONE, RESEND), ANSWER_SECONDS)
        if status[0] != RESEND:
            break
        transfer.on_status(*status)
    while status[0] != DONE:
        report("Installing", status[1])
        status = await answer(link, (INSTALLING, DONE), INSTALL_SECONDS)


async def update(connect: Connect, image: bytes, sig: bytes, report: Report) -> None:
    """Uploads over links made by `connect`, resuming after a lost one.

    Gives up when the transfer has not moved on for RESUME_SECONDS, however
    often a connection could be made in between.
    """
    sig_version(sig, image)  # refuse a wrong pair before connecting
    transfer = Transfer(image)
    furthest = 0
    lost_at = None
    while True:
        try:
            async with connect() as link:
                await upload(link, transfer, sig, report)
                return
        except Disconnected as error:
            if transfer.acked > furthest:
                furthest, lost_at = transfer.acked, None
            lost_at = lost_at or time.monotonic()
            if time.monotonic() - lost_at > RESUME_SECONDS:
                raise UpdateError(f"the connection does not come back: {error}. Is the "
                                  "computer paired with the player? (docs/ble.md)") from error
            print(f"\nble_dfu: connection lost ({error}), connecting again", file=sys.stderr)
            await asyncio.sleep(RETRY_SECONDS)


class BleakLink:
    def __init__(self, client: object, errors: type[Exception]):
        self.client = client
        self.errors = errors  # bleak's exception type
        self.statuses: asyncio.Queue = asyncio.Queue()

    def on_notify(self, _: object, data: bytearray) -> None:
        self.statuses.put_nowait(STATUS.unpack(bytes(data)))

    async def write(self, uuid: str, data: bytes, response: bool) -> None:
        try:
            await self.client.write_gatt_char(uuid, data, response=response)
        except (self.errors, OSError, EOFError) as error:
            if not self.client.is_connected:
                raise Disconnected(str(error)) from error
            raise UpdateError(f"write failed: {error}. Is the computer paired with the "
                              "player? (docs/ble.md)") from error

    async def control(self, data: bytes) -> None:
        await self.write(CONTROL_UUID, data, True)

    async def data(self, data: bytes) -> None:
        await self.write(DATA_UUID, data, False)

    async def status(self, seconds: float) -> Status | None:
        if not self.statuses.empty():
            return self.statuses.get_nowait()
        if not self.client.is_connected:
            raise Disconnected("disconnected")
        if seconds <= 0:
            return None
        with contextlib.suppress(asyncio.TimeoutError):
            return await asyncio.wait_for(self.statuses.get(), seconds)
        return None


def bleak_connector(address: str) -> Connect:
    try:
        from bleak import BleakClient
        from bleak.exc import BleakError
    except ImportError as error:
        raise UpdateError("the Python package `bleak` is missing: pip install bleak") from error

    @contextlib.asynccontextmanager
    async def connect():
        client = BleakClient(address)
        try:
            await client.connect()
        except (BleakError, OSError, asyncio.TimeoutError) as error:
            raise Disconnected(str(error) or "not found") from error
        try:
            link = BleakLink(client, BleakError)
            try:
                await client.start_notify(CONTROL_UUID, link.on_notify)
            except (BleakError, OSError) as error:
                raise UpdateError(f"the update service is not usable: {error}") from error
            yield link
        finally:
            with contextlib.suppress(BleakError, OSError, EOFError):
                await client.disconnect()

    return connect


def print_progress(what: str, percent: int) -> None:
    print(f"\rble_dfu: {what} {percent:3d}%   ", end="", flush=True)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Update the player over Bluetooth LE.")
    parser.add_argument("address", help="the player's Bluetooth address")
    parser.add_argument("image", help="aka_walkman.bin")
    parser.add_argument("sig", help="aka_walkman.sig")
    args = parser.parse_args(argv)
    try:
        with open(args.image, "rb") as source:
            image = source.read()
        with open(args.sig, "rb") as source:
            sig = source.read()
        asyncio.run(update(bleak_connector(args.address), image, sig, print_progress))
    except (OSError, UpdateError) as error:
        print(f"\nble_dfu: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("\nble_dfu: interrupted", file=sys.stderr)
        return 1
    print("\nble_dfu: update ok, the player restarts")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
