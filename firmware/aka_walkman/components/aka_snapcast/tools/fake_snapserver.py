#!/usr/bin/env python3
"""A stand-in for a Snapcast server, enough to check the player's client:
connect, play (pcm, flac, opus), time sync, volume, mute, server loss and
reconnect. It follows doc/binary_protocol.md of snapcast v0.31.0; it is not a
real server and proves nothing about one.

  fake_snapserver.py --codec flac --mdns --script "20:volume 20,40:mute"
  fake_snapserver.py --fixtures DIR      # write the host tests' messages

Commands, from stdin or --script (seconds after start): volume N, mute, unmute,
buffer MS, stop (no more audio), start, down (drop clients, refuse new ones),
up, codec NAME, quit.

The signal is a 1 kHz tone at -30 dBFS with a louder click each second.
MAC addresses that clients send are printed as <mac>.
"""
import argparse
import array
import json
import math
import os
import re
import selectors
import socket
import struct
import subprocess
import sys
import tempfile
import time

HEADER = struct.Struct("<HHHiiiiI")
CODEC_HEADER, WIRE_CHUNK, SERVER_SETTINGS, TIME, HELLO, CLIENT_INFO = 1, 2, 3, 4, 5, 7
MAC = re.compile(r"(?i)\b[0-9a-f]{2}([:-][0-9a-f]{2}){5}\b")
CHUNK_MS = 20
LOOP_SECONDS = 2
TONE_HZ = 1000
TONE_DB = -30.0
CLICK_DB = -18.0
STREAM_NAME = "fake stream"
START = time.monotonic()


def log(text):
    print(f"[{time.monotonic() - START:8.3f}] {MAC.sub('<mac>', text)}", flush=True)


def stamp(seconds):
    whole = math.floor(seconds)
    return int(whole), int((seconds - whole) * 1e6)


def message(kind, body, refers_to=0, clock=time.monotonic):
    sec, usec = stamp(clock())
    return HEADER.pack(kind, 0, refers_to, sec, usec, 0, 0, len(body)) + body


def block(data):
    return struct.pack("<I", len(data)) + data


def settings_message(volume, muted, buffer_ms, latency=0):
    text = json.dumps({"bufferMs": buffer_ms, "latency": latency, "muted": muted,
                       "volume": volume}, separators=(",", ":"))
    return message(SERVER_SETTINGS, block(text.encode()))


def codec_message(codec, header):
    return message(CODEC_HEADER, block(codec.encode()) + block(header))


def chunk_message(at, data):
    sec, usec = stamp(at)
    return message(WIRE_CHUNK, struct.pack("<ii", sec, usec) + block(data))


# ---------------- the signal ----------------

def signal(rate, bits, seconds):
    """Interleaved stereo integers."""
    full = (1 << (bits - 1)) - 1
    tone = full * 10 ** (TONE_DB / 20)
    click = full * 10 ** (CLICK_DB / 20)
    out = []
    for n in range(rate * seconds):
        value = tone * math.sin(2 * math.pi * TONE_HZ * n / rate)
        if n % rate < rate // 500:
            value = click if (n * 4000 // rate) % 2 == 0 else -click
        sample = int(round(value))
        out.append(sample)
        out.append(sample)
    return out


def raw_bytes(samples, bits):
    if bits == 16:
        return array.array("h", samples).tobytes()
    return array.array("i", samples).tobytes()  # 24 bits in 4 bytes


# ---------------- the codecs: (header, [(frames, payload)]) ----------------

def riff_header(rate, bits, channels=2):
    block_align = channels * ((bits + 7) // 8)
    return struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36, b"WAVE", b"fmt ", 16, 1, channels,
                       rate, rate * bits * channels // 8, block_align, bits, b"data", 0)


def encode_pcm(rate, bits):
    data = raw_bytes(signal(rate, bits, LOOP_SECONDS), bits)
    per_chunk = rate * CHUNK_MS // 1000
    size = per_chunk * 2 * (2 if bits == 16 else 4)
    chunks = [(per_chunk, data[i:i + size]) for i in range(0, len(data), size)]
    return riff_header(rate, bits), chunks


def crc(data, poly, width):
    value = 0
    top = 1 << (width - 1)
    mask = (1 << width) - 1
    for byte in data:
        value ^= byte << (width - 8)
        for _ in range(8):
            value = ((value << 1) ^ poly if value & top else value << 1) & mask
    return value


def flac_frame_starts(data, start):
    """Where the frames of a FLAC stream begin, by header and CRC."""
    starts = [start]
    at = start + 2
    while True:
        at = data.find(b"\xff\xf8", at)
        if at < 0:
            return starts
        if at - starts[-1] > 8 and crc(data[starts[-1]:at], 0x8005, 16) == 0:
            starts.append(at)
        at += 1


def flac_stream(rate, bits, block_frames, seconds):
    samples = signal(rate, bits, seconds)
    if bits == 16:
        data = array.array("h", samples).tobytes()
    else:
        data = b"".join(struct.pack("<i", s)[:3] for s in samples)
    command = ["flac", "--silent", "--stdout", "--force-raw-format", "--endian=little",
               "--sign=signed", "--channels=2", f"--bps={bits}", f"--sample-rate={rate}",
               f"--blocksize={block_frames}", "-"]
    out = subprocess.run(command, input=data, capture_output=True, check=True).stdout
    at = 4
    while True:  # the metadata blocks
        head = out[at]
        at += 4 + int.from_bytes(out[at + 1:at + 4], "big")
        if head & 0x80:
            return out, at


def encode_flac(rate, bits):
    block_frames = rate * CHUNK_MS // 1000
    out, first = flac_stream(rate, bits, block_frames, LOOP_SECONDS)
    header = bytearray(out[:first])
    header[8 + 13] &= 0xF0  # total samples unknown, as a live stream has it
    header[8 + 14:8 + 18] = b"\x00" * 4
    starts = flac_frame_starts(out, first) + [len(out)]
    chunks = [(block_frames, out[a:b]) for a, b in zip(starts, starts[1:])]
    return bytes(header), chunks


def ogg_packets(data):
    at = 0
    packet = b""
    while at < len(data):
        segments = data[at + 26]
        table = data[at + 27:at + 27 + segments]
        body = at + 27 + segments
        for size in table:
            packet += data[body:body + size]
            body += size
            if size < 255:
                yield packet
                packet = b""
        at = body


def encode_opus(rate, bits):
    del rate, bits  # Opus is always 48000:16
    data = raw_bytes(signal(48000, 16, LOOP_SECONDS), 16)
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, "out.opus")
        command = ["ffmpeg", "-loglevel", "error", "-f", "s16le", "-ar", "48000", "-ac", "2",
                   "-i", "-", "-c:a", "libopus", "-frame_duration", str(CHUNK_MS),
                   "-b:a", "192k", "-y", path]
        subprocess.run(command, input=data, check=True)
        with open(path, "rb") as file:
            packets = list(ogg_packets(file.read()))
    header = struct.pack("<IIHH", 0x4F505553, 48000, 16, 2)
    # Without the last, which only carries the encoder's delay: the loop has to
    # be exactly as long as the signal.
    return header, [(960, p) for p in packets[2:2 + LOOP_SECONDS * 1000 // CHUNK_MS]]


ENCODERS = {"pcm": encode_pcm, "flac": encode_flac, "opus": encode_opus}


def encode(codec, rate, bits):
    if codec in ENCODERS:
        return ENCODERS[codec](rate, bits)
    header, chunks = encode_pcm(rate, bits)
    return header, chunks  # a codec name the client does not know


# ---------------- the server ----------------

class Client:
    def __init__(self, sock):
        self.sock = sock
        self.data = b""
        self.id = ""
        self.ready = False


class Server:
    def __init__(self, args):
        self.args = args
        self.rate = 48000 if args.codec == "opus" else args.rate
        self.volume, self.muted, self.buffer_ms = args.volume, False, args.buffer
        self.playing = True
        self.codec = args.codec
        self.header, self.chunks = encode(self.codec, self.rate, args.bits)
        self.selector = selectors.DefaultSelector()
        self.clients = {}
        self.listeners = []
        self.index = 0
        self.next_at = time.monotonic()
        self.epoch = None
        self.done = False
        self.publisher = None

    def listen(self):
        for port, handler in ((self.args.port, self.accept),
                              (self.args.control, self.accept_control)):
            sock = socket.socket()
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            sock.bind((self.args.bind, port))
            sock.listen(4)
            self.selector.register(sock, selectors.EVENT_READ, handler)
            self.listeners.append(sock)
        if self.args.mdns:
            self.publisher = subprocess.Popen(
                ["avahi-publish-service", "fake-snapserver", "_snapcast._tcp",
                 str(self.args.port)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        log(f"listening port={self.args.port} codec={self.codec} rate={self.rate}")

    def down(self):
        for sock in list(self.clients):
            self.drop(sock)
        for sock in self.listeners:
            self.selector.unregister(sock)
            sock.close()
        self.listeners = []
        if self.publisher:
            self.publisher.terminate()
            self.publisher.wait()
            self.publisher = None

    def accept(self, listener):
        sock, _ = listener.accept()
        sock.settimeout(2)
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)  # as snapserver does
        self.clients[sock] = Client(sock)
        self.selector.register(sock, selectors.EVENT_READ, self.read)
        log("client connected")

    def accept_control(self, listener):
        sock, _ = listener.accept()
        sock.settimeout(2)
        try:
            sock.recv(4096)
            groups = [{"clients": [{"id": c.id}], "stream_id": STREAM_NAME}
                      for c in self.clients.values()]
            reply = {"id": 1, "jsonrpc": "2.0", "result": {"server": {"groups": groups}}}
            sock.sendall(json.dumps(reply).encode() + b"\r\n")
            log("status asked")
        except OSError as error:
            log(f"control: {error}")
        sock.close()

    def drop(self, sock):
        if sock in self.clients:
            del self.clients[sock]
            self.selector.unregister(sock)
            sock.close()
            log("client gone")

    def send(self, sock, data):
        try:
            sock.sendall(data)
        except OSError:
            self.drop(sock)

    def read(self, sock):
        client = self.clients[sock]
        try:
            data = sock.recv(65536)
        except OSError:
            data = b""
        if not data:
            self.drop(sock)
            return
        client.data += data
        while len(client.data) >= HEADER.size:
            kind, ident, _, sec, usec, _, _, size = HEADER.unpack_from(client.data)
            if len(client.data) < HEADER.size + size:
                return
            body = client.data[HEADER.size:HEADER.size + size]
            client.data = client.data[HEADER.size + size:]
            self.handle(client, kind, ident, sec + usec / 1e6, body)

    def handle(self, client, kind, ident, sent, body):
        if kind == TIME:
            now = time.monotonic()
            latency = now - sent
            sec, usec = stamp(latency)
            self.send(client.sock, message(TIME, struct.pack("<ii", sec, usec), ident))
        elif kind == HELLO:
            hello = json.loads(body[4:])
            client.id = hello["ID"]
            log(f"hello {json.dumps(hello)}")
            self.send(client.sock, settings_message(self.volume, self.muted, self.buffer_ms))
            self.send(client.sock, codec_message(self.codec, self.header))
            client.ready = True
        elif kind == CLIENT_INFO:
            info = json.loads(body[4:])
            self.volume = info["volume"]
            log(f"client info volume={info['volume']} muted={info['muted']}")
        else:
            log(f"unknown message type={kind}")

    def broadcast(self, data):
        for sock, client in list(self.clients.items()):
            if client.ready:
                self.send(sock, data)

    def settings(self):
        self.broadcast(settings_message(self.volume, self.muted, self.buffer_ms))

    def command(self, line):
        words = line.split()
        if not words:
            return
        log(f"command {line.strip()}")
        name, value = words[0], words[1] if len(words) > 1 else ""
        if name == "volume":
            self.volume = int(value)
            self.settings()
        elif name in ("mute", "unmute"):
            self.muted = name == "mute"
            self.settings()
        elif name == "buffer":
            self.buffer_ms = int(value)
            self.settings()
        elif name in ("stop", "start"):
            self.playing = name == "start"
            self.next_at = time.monotonic()
            self.epoch = None  # said again, with the next chunk
        elif name == "down":
            self.down()
        elif name == "up":
            self.listen()
        elif name == "codec":
            self.codec = value
            self.header, self.chunks = encode(value, self.rate, self.args.bits)
            self.index = 0
            self.broadcast(codec_message(value, self.header))
        elif name == "quit":
            self.done = True
        else:
            log("unknown command")

    def produce(self):
        now = time.monotonic()
        if self.epoch is None:
            self.epoch = self.next_at
            log(f"stream epoch={self.epoch:.6f}")
        while self.next_at <= now:
            frames, payload = self.chunks[self.index % len(self.chunks)]
            if self.playing:
                self.broadcast(chunk_message(self.next_at, payload))
                self.index += 1
            self.next_at += frames / self.rate

    def run(self, script):
        os.set_blocking(sys.stdin.fileno(), False)
        try:
            self.selector.register(sys.stdin, selectors.EVENT_READ,
                                   lambda stream: self.command(stream.readline()))
        except (OSError, ValueError, KeyError):
            pass  # stdin is a file or closed
        began = time.monotonic()
        self.listen()
        while not self.done:
            while script and time.monotonic() - began >= script[0][0]:
                self.command(script.pop(0)[1])
            for key, _ in self.selector.select(timeout=0.005):
                if key.fileobj is sys.stdin:
                    line = sys.stdin.readline()
                    if not line:
                        self.selector.unregister(sys.stdin)
                        continue
                    self.command(line)
                elif key.fileobj in self.listeners or key.fileobj in self.clients:
                    key.data(key.fileobj)
            self.produce()
        self.down()


# ---------------- the fixtures of the host tests ----------------

def write_fixtures(folder):
    """Server messages for the host tests: PCM bytes are a counting ramp, FLAC
    and Opus are real encoder output."""
    ramp = array.array("h", [v for n in range(960) for v in (n, -n)]).tobytes()
    flac_header, flac_chunks = encode_flac(48000, 16)
    opus_header, opus_chunks = encode_opus(48000, 16)
    two_flac = flac_chunks[0][1] + flac_chunks[1][1]
    # One send time for all, so that a new run writes the same files.
    message.__defaults__ = (0, lambda: 100.0)
    files = {
        "settings.bin": settings_message(35, False, 1000, 20),
        "settings_volume.bin": settings_message(80, False, 1000, 20),
        "settings_mute.bin": settings_message(80, True, 1000, 20),
        "codec_pcm.bin": codec_message("pcm", riff_header(48000, 16)),
        "codec_pcm24.bin": codec_message("pcm", riff_header(96000, 24)),
        "codec_flac.bin": codec_message("flac", flac_header),
        "codec_opus.bin": codec_message("opus", opus_header),
        "codec_unknown.bin": codec_message("ogg", b"OggS\x00\x02"),
        "chunk_pcm.bin": chunk_message(100.5, ramp),
        "chunk_flac.bin": chunk_message(100.5, flac_chunks[0][1]),
        "chunk_flac2.bin": chunk_message(100.5, two_flac),
        "chunk_opus.bin": chunk_message(100.5, opus_chunks[1][1]),
        "time.bin": message(TIME, struct.pack("<ii", *stamp(0.25)), 1),
    }
    os.makedirs(folder, exist_ok=True)
    for name, data in files.items():
        with open(os.path.join(folder, name), "wb") as file:
            file.write(data)
    print(f"wrote {len(files)} files to {folder}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--port", type=int, default=1704)
    parser.add_argument("--control", type=int, default=1705)
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--codec", default="flac")
    parser.add_argument("--rate", type=int, default=48000)
    parser.add_argument("--bits", type=int, default=16, choices=(16, 24))
    parser.add_argument("--buffer", type=int, default=1000)
    parser.add_argument("--volume", type=int, default=100)
    parser.add_argument("--mdns", action="store_true", help="advertise with avahi")
    parser.add_argument("--script", default="", help='"10:mute,15:unmute"')
    parser.add_argument("--fixtures", metavar="DIR")
    args = parser.parse_args()
    if args.fixtures:
        write_fixtures(args.fixtures)
        return
    script = []
    for item in filter(None, args.script.split(",")):
        at, _, command = item.partition(":")
        script.append((float(at), command))
    server = Server(args)
    try:
        server.run(sorted(script))
    except KeyboardInterrupt:
        server.down()


if __name__ == "__main__":
    main()
