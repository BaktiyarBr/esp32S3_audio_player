"""A stand-in AirPlay 1 receiver on localhost that records what pyatv sends.
usage: fake.py FILE SECONDS RECORD_DELAY_MS RTSP_DELAY_MS OUT.csv
STAND_IN_STALL and STAND_IN_OLD_TIMING: see stand_in.py."""
import asyncio, struct, sys, time
from ipaddress import IPv4Address
from pathlib import Path

import pyatv
from pyatv import conf
from pyatv.const import Protocol

sys.path.insert(0, str(Path(__file__).parent))
import stand_in  # noqa: E402

stand_in.apply()

path, seconds, record_ms, rtsp_ms, out = sys.argv[1], float(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
rows = []
def now_ntp():
    return time.time() + 0x83AA7E80

class Udp(asyncio.DatagramProtocol):
    def __init__(self, kind): self.kind = kind
    def datagram_received(self, data, addr):
        t = now_ntp()
        if self.kind == "control" and data[1] & 0x7F == 0x54:
            rtp_less, sec, frac, rtp = struct.unpack(">IIII", data[4:20])
            rows.append(("sync", t, rtp_less, sec + frac / 2**32, rtp))
        elif self.kind == "audio" and data[1] & 0x7F == 0x60:
            seq, rtp = struct.unpack(">HI", data[2:8])
            rows.append(("audio", t, rtp, seq, len(data) - 12))

async def rtsp(reader, writer, ports):
    try:
        while True:
            head = await reader.readuntil(b"\r\n\r\n")
            lines = head.decode().split("\r\n")
            method = lines[0].split()[0]
            hdr = dict(l.split(": ", 1) for l in lines[1:] if ": " in l)
            if int(hdr.get("Content-Length", 0)):
                await reader.readexactly(int(hdr["Content-Length"]))
            rows.append(("rtsp", now_ntp(), method, 0, 0))
            await asyncio.sleep((record_ms if method == "RECORD" else rtsp_ms) / 1000)
            extra = ""
            code = "200 OK"
            if method == "SETUP":
                extra = ("Transport: RTP/AVP/UDP;unicast;mode=record;server_port=%d;"
                         "control_port=%d;timing_port=%d\r\nSession: 1\r\n") % ports
            if method == "GET":
                code = "404 Not Found"
            writer.write(f"RTSP/1.0 {code}\r\nCSeq: {hdr.get('CSeq', '0')}\r\n{extra}Content-Length: 0\r\n\r\n".encode())
            await writer.drain()
    except (asyncio.IncompleteReadError, ConnectionError):
        pass

async def main():
    loop = asyncio.get_running_loop()
    ports = []
    for kind in ("audio", "control", "timing"):
        t, _ = await loop.create_datagram_endpoint(lambda k=kind: Udp(k), local_addr=("127.0.0.1", 0))
        ports.append(t.get_extra_info("sockname")[1])
    server = await asyncio.start_server(lambda r, w: rtsp(r, w, tuple(ports)), "127.0.0.1", 0)
    port = server.sockets[0].getsockname()[1]
    config = conf.AppleTV(IPv4Address("127.0.0.1"), "fake")
    config.add_service(conf.ManualService("fake", Protocol.RAOP, port, {"et": "0", "md": "0,1,2", "tp": "UDP"}))
    atv = await pyatv.connect(config, loop, protocol=Protocol.RAOP)
    rows.append(("start", now_ntp(), 0, 0, 0))
    task = asyncio.ensure_future(atv.stream.stream_file(path))
    await asyncio.wait({task}, timeout=seconds)
    if task.done() and task.exception():
        print("sender failed:", repr(task.exception()))
    task.cancel()
    Path(out).write_text("".join(",".join(map(str, r)) + "\n" for r in rows))

asyncio.run(main())
