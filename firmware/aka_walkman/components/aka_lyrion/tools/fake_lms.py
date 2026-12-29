#!/usr/bin/env python3
"""A stand-in for Lyrion Music Server: enough SlimProto to drive the player.

It answers discovery, streams generated test files over HTTP, moves to the next
track when the player asks for it, acts on the player's remote keys and takes
commands on standard input (or from --fifo):

    play [n] | stop | pause | unpause | next | vol N | unknown | status | quit

It is not Lyrion: what a real server does with these messages may differ. The
player's MAC address is never printed.
"""

import argparse
import json
import math
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import wave

RATE = 44100
LEVEL = 0.1  # -20 dBFS
TONES_HZ = 441  # a whole number of periods in every 0.1 s: the joins are smooth
IR = {0x768900FF: "voldown", 0x7689807F: "volup", 0x7689C03F: "rew",
      0x7689A05F: "fwd", 0x768920DF: "pause", 0x768910EF: "play"}
# codec letter, PCM size/rate/channels/endian, content type
FORMATS = {
    "flac": ("f", "????", "audio/flac"),
    "mp3": ("m", "????", "audio/mpeg"),
    "ogg": ("o", "????", "audio/ogg"),
    "opus": ("u", "????", "audio/ogg"),
    "aac": ("a", "2???", "audio/aac"),
    "wav": ("p", "1321", "audio/x-wav"),
    "pcm": ("p", "1321", "audio/x-pcm"),
}

START = time.monotonic()
PRINT_LOCK = threading.Lock()


def log(text):
    text = re.sub(r"(?i)\b([0-9a-f]{2}[:-]){5}[0-9a-f]{2}\b", "**:**:**:**:**:**", text)
    with PRINT_LOCK:
        print(f"{time.monotonic() - START:8.3f} {text}", flush=True)


def write_wav(path, seconds, first_frame):
    with wave.open(path, "wb") as out:
        out.setnchannels(2)
        out.setsampwidth(2)
        out.setframerate(RATE)
        frames = bytearray()
        for i in range(int(seconds * RATE)):
            t = (first_frame + i) / RATE
            value = int(32767 * LEVEL * math.sin(2 * math.pi * TONES_HZ * t))
            frames += struct.pack("<hh", value, value)
        out.writeframes(bytes(frames))


def encode(source, target, kind):
    if kind == "flac":
        command = ["flac", "--silent", "-f", "-o", target, source]
    elif kind == "mp3":
        command = ["lame", "--quiet", "-b", "192", source, target]
    else:
        codec = {"ogg": "libvorbis", "opus": "libopus", "aac": "aac"}[kind]
        command = ["ffmpeg", "-loglevel", "error", "-y", "-i", source, "-c:a", codec,
                   "-b:a", "160k", target]
    subprocess.run(command, check=True)


def make_tracks(folder, kind, count, seconds):
    """One continuous tone, cut into `count` files: a gap is audible."""
    os.makedirs(folder, exist_ok=True)
    tracks = []
    for n in range(count):
        source = os.path.join(folder, f"tone{n + 1}.wav")
        write_wav(source, seconds, int(n * seconds * RATE))
        if kind == "wav":
            path = source
        elif kind == "pcm":
            path = os.path.join(folder, f"tone{n + 1}.pcm")
            with wave.open(source, "rb") as src, open(path, "wb") as out:
                out.write(src.readframes(src.getnframes()))
        else:
            path = os.path.join(folder, f"tone{n + 1}.{kind}")
            encode(source, path, kind)
        tracks.append(path)
    return tracks


class Server:
    def __init__(self, args, tracks):
        self.args = args
        self.tracks = tracks
        self.client = None
        self.send_lock = threading.Lock()
        self.track = 0
        self.volume = args.volume
        self.paused = False
        self.playing = False
        self.events = []  # for the tests: (time, word)

    # ---- to the player ----

    def send(self, opcode, payload):
        frame = opcode + payload
        with self.send_lock:
            if self.client is None:
                return
            try:
                self.client.sendall(struct.pack(">H", len(frame)) + frame)
            except OSError:
                pass

    def strm(self, command, value=0, codec="m", pcm="????", autostart="1", request=b""):
        head = struct.pack(">ccc4sBBBcBBBIHI", command.encode(), autostart.encode(),
                           codec.encode(), pcm.encode(), self.args.threshold, 0, 0, b"0",
                           0, 0, 0, value,
                           self.args.http_port if command == "s" else 0, 0)
        self.send(b"strm", head + request)

    def set_volume(self, volume):
        self.volume = max(0, min(100, volume))
        # Half a dB a step, silent at 0.
        gain = 0 if self.volume == 0 else round(65536 * 10 ** ((self.volume - 100) / 40))
        self.send(b"audg", struct.pack(">IIBBII", 0, 0, 1, 255, gain, gain))
        log(f"server volume={self.volume}")

    def play(self, index):
        self.track = index % len(self.tracks)
        codec, pcm, _ = FORMATS[self.args.format]
        request = f"GET /stream?track={self.track} HTTP/1.0\r\n\r\n".encode()
        self.playing, self.paused = True, False
        log(f"server play track={self.track + 1} format={self.args.format}")
        self.strm("s", codec=codec, pcm=pcm, request=request)

    def command(self, line):
        words = line.split()
        if not words:
            return
        name = words[0]
        if name == "play":
            self.strm("q")
            self.play(int(words[1]) - 1 if len(words) > 1 else 0)
        elif name == "stop":
            self.playing = False
            self.strm("q")
        elif name == "pause":
            self.paused = True
            self.strm("p")
        elif name == "unpause":
            self.paused = False
            self.strm("u")
        elif name == "next":
            self.command(f"play {self.track + 2}")
        elif name == "vol":
            self.set_volume(int(words[1]))
        elif name == "unknown":
            self.strm("q")
            self.strm("s", codec="w", request=b"GET /stream?track=0 HTTP/1.0\r\n\r\n")
        elif name == "status":
            log(f"server connected={self.client is not None} track={self.track + 1} "
                f"volume={self.volume} playing={self.playing} paused={self.paused}")
        elif name == "quit":
            os._exit(0)

    # ---- from the player ----

    def remote_key(self, code):
        key = IR.get(code, hex(code))
        log(f"player key={key}")
        self.events.append(key)
        if key in ("volup", "voldown"):
            self.set_volume(self.volume + (2 if key == "volup" else -2))
        elif key == "pause":
            self.command("unpause" if self.paused else "pause")
        elif key == "play":
            if self.playing:
                self.command("unpause")
            else:
                self.play(self.track)
        elif key == "fwd":
            self.command("next")
        elif key == "rew":
            self.command(f"play {self.track or len(self.tracks)}")

    def status(self, data):
        event = data[:4].decode("ascii", "replace")
        fields = struct.unpack(">4sBBBIIIIHIIIIHIIH", data[:53])
        size, fill, received = fields[4], fields[5], fields[7]
        output_full, elapsed = fields[11], fields[14]
        self.events.append(event)
        log(f"player {event} received={received} stream={fill}/{size} "
            f"output={output_full} elapsed_ms={elapsed}")
        if event == "STMd" and self.playing:
            if self.track + 1 < len(self.tracks):
                self.play(self.track + 1)
        elif event == "STMu":
            self.playing = False
            log("server playlist over")

    def message(self, opcode, data):
        if opcode == b"HELO":
            capabilities = data[36:].decode("ascii", "replace")
            log(f"player HELO again={data[24] != 0} capabilities={capabilities}")
            self.events.append("HELO")
            self.send(b"setd", b"\0")
            self.send(b"aude", b"\1\1")
            self.set_volume(self.volume)
            if self.args.autoplay:
                threading.Timer(self.args.autoplay, self.play, [0]).start()
        elif opcode == b"STAT":
            self.status(data)
        elif opcode == b"IR  ":
            self.remote_key(struct.unpack(">I", data[6:10])[0])
        elif opcode == b"SETD":
            log(f"player name={data[1:].rstrip(bytes(1)).decode('utf-8', 'replace')}")
        elif opcode == b"RESP":
            log(f"player RESP bytes={len(data)}")
            self.events.append("RESP")
        else:
            log(f"player {opcode!r} bytes={len(data)}")
            self.events.append(opcode.decode("ascii", "replace").strip())

    def read_player(self, client):
        stream = client.makefile("rb")
        while True:
            head = stream.read(8)
            if len(head) < 8:
                break
            opcode, length = head[:4], struct.unpack(">I", head[4:])[0]
            if length > 65536:
                break
            data = stream.read(length)
            if len(data) < length:
                break
            self.message(opcode, data)

    def serve_players(self, listener):
        while True:
            client, address = listener.accept()
            log(f"player connected from {address[0]}")
            with self.send_lock:
                self.client = client
            try:
                self.read_player(client)
            except OSError:
                pass
            with self.send_lock:
                self.client = None
            client.close()
            self.playing = False
            log("player disconnected")

    def ping(self):
        while True:
            time.sleep(5)
            self.strm("t", value=int((time.monotonic() - START) * 1000))

    # ---- HTTP: the streams and the JSON interface ----

    def serve_http(self, client):
        client.settimeout(30)
        request = b""
        while b"\r\n\r\n" not in request and len(request) < 8192:
            part = client.recv(1024)
            if not part:
                return
            request += part
        head, _, body = request.partition(b"\r\n\r\n")
        if head.startswith(b"POST /jsonrpc.js"):
            length = int(re.search(rb"Content-Length: (\d+)", head).group(1))
            while len(body) < length:
                body += client.recv(1024)
            json.loads(body)  # the player's request has to be JSON
            log("player asked what is playing")
            song = {"title": f"Test tone {self.track + 1}", "artist": "Fake LMS",
                    "album": "Gapless check", "duration": self.args.seconds}
            reply = json.dumps({"result": {"playlist_loop": [song]}}).encode()
            client.sendall(b"HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n"
                           + reply)
            return
        found = re.match(rb"GET /stream\?track=(\d+)", head)
        if not found:
            client.sendall(b"HTTP/1.0 404 Not Found\r\n\r\n")
            return
        path = self.tracks[int(found.group(1))]
        log(f"server streaming {os.path.basename(path)}")
        kind = FORMATS[self.args.format][2]
        client.sendall(f"HTTP/1.0 200 OK\r\nContent-Type: {kind}\r\n\r\n".encode())
        client.settimeout(None)  # a full player takes its time
        with open(path, "rb") as source:
            shutil.copyfileobj(source, client.makefile("wb"), 4096)

    def http_connection(self, client):
        try:
            self.serve_http(client)
        except (OSError, ValueError, AttributeError):
            pass  # the player closed a stream it no longer wants
        finally:
            client.close()

    def serve_streams(self, listener):
        while True:
            client, _ = listener.accept()
            threading.Thread(target=self.http_connection, args=[client], daemon=True).start()

    def serve_discovery(self, udp):
        port = str(self.args.http_port).encode()
        while True:
            data, address = udp.recvfrom(256)
            if data[:1] == b"e":
                log(f"discovery from {address[0]}")
                udp.sendto(b"ENAME\x04fakeJSON" + bytes([len(port)]) + port, address)


def listen(host, port):
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind((host, port))
    listener.listen(8)
    return listener


def commands(server, fifo):
    while fifo:
        with open(fifo) as source:
            for line in source:
                server.command(line)
    for line in sys.stdin:
        server.command(line)
    threading.Event().wait()  # no more commands: keep serving


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=3483)
    parser.add_argument("--http-port", type=int, default=9000)
    parser.add_argument("--media", required=True, help="folder for the test files")
    parser.add_argument("--format", choices=sorted(FORMATS), default="flac")
    parser.add_argument("--tracks", type=int, default=3)
    parser.add_argument("--seconds", type=float, default=20)
    parser.add_argument("--volume", type=int, default=50)
    parser.add_argument("--threshold", type=int, default=64, help="KB before the start")
    parser.add_argument("--autoplay", type=float, default=0,
                        help="seconds after HELO; 0: wait for a command")
    parser.add_argument("--fifo", help="read commands from this named pipe")
    parser.add_argument("--no-discovery", action="store_true")
    args = parser.parse_args()

    server = Server(args, make_tracks(args.media, args.format, args.tracks, args.seconds))
    jobs = [(server.serve_players, listen(args.bind, args.port)),
            (server.serve_streams, listen(args.bind, args.http_port))]
    if not args.no_discovery:
        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        udp.bind(("", args.port))
        jobs.append((server.serve_discovery, udp))
    for target, argument in jobs:
        threading.Thread(target=target, args=[argument], daemon=True).start()
    threading.Thread(target=server.ping, daemon=True).start()
    log(f"server ready port={args.port} http={args.http_port}")
    commands(server, args.fifo)


if __name__ == "__main__":
    main()
