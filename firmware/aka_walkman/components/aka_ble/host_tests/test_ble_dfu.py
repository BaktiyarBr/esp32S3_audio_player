#!/usr/bin/env python3
"""tools/ble_dfu.py against the firmware's protocol code (dfu_sim).

    test_ble_dfu.py <dfu_sim> <ble_dfu.py>
"""
import asyncio
import contextlib
import importlib.util
import struct
import subprocess
import sys

SIM, TOOL = sys.argv[1], sys.argv[2]
spec = importlib.util.spec_from_file_location("ble_dfu", TOOL)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)


def make_files(size: int) -> tuple[bytes, bytes]:
    image = bytes((i * 7 + i // 251) & 0xFF for i in range(size))
    header = tool.SIG_HEADER.pack(tool.SIG_MAGIC, 1, tool.SIG_HEADER.size,
                                  b"aka_walkman_v1", b"9.9.9", size)
    return image, header + bytes(tool.SIG_BYTES - len(header))


class SimLink:
    """A link to the simulator that loses, damages and drops as told."""

    def __init__(self, sim: subprocess.Popen, faults: dict[str, int]):
        self.sim = sim
        self.faults = faults
        self.pending = []

    def send(self, kind: bytes, data: bytes) -> None:
        self.sim.stdin.write(kind + struct.pack("<H", len(data)) + data)
        self.sim.stdin.flush()
        if kind in (b"C", b"D"):
            status = tool.STATUS.unpack(self.sim.stdout.read(tool.STATUS.size))
            if status[0]:
                self.pending.append(status)

    async def control(self, data: bytes) -> None:
        self.send(b"C", data)
        if data[0] == tool.OP_FINISH:
            self.pending.append((tool.DONE, 0, 0))

    async def data(self, data: bytes) -> None:
        offset = struct.unpack_from("<I", data)[0]
        number = offset // tool.CHUNK_BYTES + 1
        if self.faults.get("drop") == number:
            del self.faults["drop"]
            return
        if self.faults.get("corrupt") == number:
            del self.faults["corrupt"]
            data = data[:-1] + bytes([data[-1] ^ 1])
        if self.faults.get("disconnect") == number:
            del self.faults["disconnect"]
            self.send(b"X", b"")
            raise tool.Disconnected("test")
        self.send(b"D", data)

    async def status(self, _seconds: float) -> tuple | None:
        return self.pending.pop(0) if self.pending else None


def run(size: int, faults: dict[str, int]) -> list:
    image, sig = make_files(size)
    seen = []
    with subprocess.Popen([SIM], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as sim:
        @contextlib.asynccontextmanager
        async def connect():
            yield SimLink(sim, faults)

        asyncio.run(tool.update(connect, image, sig, lambda *what: seen.append(what)))
        sim.stdin.write(b"Q\0\0")
        sim.stdin.flush()
        length = struct.unpack("<I", sim.stdout.read(4))[0]
        assert sim.stdout.read(length) == image, "the image differs"
        sim.stdin.close()
    assert sim.returncode == 0
    return seen


def gives_up_without_progress() -> None:
    """A link that can always be made and drops at once is not tried forever."""
    image, sig = make_files(1000)
    tries = []

    class Dropping:
        async def control(self, _data: bytes) -> None:
            raise tool.Disconnected("test")

    @contextlib.asynccontextmanager
    async def connect():
        tries.append(1)
        yield Dropping()

    tool.RESUME_SECONDS = 0.05
    tool.RETRY_SECONDS = 0.01
    try:
        asyncio.run(tool.update(connect, image, sig, lambda *_: None))
    except tool.UpdateError:
        assert len(tries) > 1
        return
    raise AssertionError("it did not give up")


def main() -> None:
    tool.RETRY_SECONDS = 0.0
    assert tool.crc16(b"123456789") == 0x29B1
    image, sig = make_files(1000)
    assert len(tool.start_packet(image, sig)) == 193
    for wrong in (sig[:-1], b"X" + sig[1:]):
        try:
            tool.sig_version(wrong, image)
        except tool.UpdateError:
            continue
        raise AssertionError("a wrong .sig was taken")

    run(1, {})
    run(240 * 16, {})
    seen = run(1024 * 1024, {"drop": 100, "corrupt": 200, "disconnect": 2185})
    assert any(what == "Resuming at" and 40 < percent <= 50 for what, percent in seen), seen
    gives_up_without_progress()
    print("ok")


if __name__ == "__main__":
    main()
