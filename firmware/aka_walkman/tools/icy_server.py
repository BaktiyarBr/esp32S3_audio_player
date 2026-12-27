#!/usr/bin/env python3
"""A small internet radio station for testing the player's radio.

Serves one audio file as a live ICY stream at /stream (every path that is not a
page serves the stream), with a title that changes, and a web page at
/index.html that is not audio.

    icy_server.py --file song.mp3 --port 8000 --loop
    icy_server.py --file song.mp3 --port 8443 --cert c.pem --key k.pem

A first burst fills the listener's buffer, as real stations do; after it the
data comes at the file's bit rate. Listeners' addresses are not printed.
"""

import argparse
import itertools
import pathlib
import socket
import socketserver
import ssl
import sys
import time
from collections.abc import Iterator

CONTENT_TYPES = {
    ".mp3": "audio/mpeg",
    ".aac": "audio/aac",
    ".ogg": "audio/ogg",
    ".opus": "audio/ogg",
    ".flac": "audio/flac",
}
PAGE = b"<!DOCTYPE html><html><body>Not a stream.</body></html>\n"
CHUNK = 2048
BURST_SECONDS = 6
# MPEG-1 and MPEG-2 layer III, kbit/s by the header's bit rate index.
MP3_KBPS = {
    3: (0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320),
    2: (0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160),
}


def mp3_kbps(data: bytes) -> int | None:
    """The bit rate of the first layer III frame, or None."""
    start = 0
    if data[:3] == b"ID3" and len(data) > 10:
        size = 0
        for byte in data[6:10]:
            size = size << 7 | byte & 0x7F
        start = 10 + size
    for at in range(start, min(len(data) - 3, start + 65536)):
        version = data[at + 1] >> 3 & 3
        if data[at] != 0xFF or data[at + 1] & 0xE6 != 0xE2 or version == 1:
            continue
        index = data[at + 2] >> 4
        if 0 < index < 15:
            return MP3_KBPS[3 if version == 3 else 2][index]
    return None


def title_block(title: str) -> bytes:
    text = f"StreamTitle='{title}';".encode()[: 255 * 16]
    blocks = (len(text) + 15) // 16
    return bytes([blocks]) + text.ljust(blocks * 16, b"\0")


def audio_chunks(data: bytes, loop: bool) -> Iterator[bytes]:
    for _ in itertools.count() if loop else range(1):
        for at in range(0, len(data), CHUNK):
            yield data[at : at + CHUNK]


class Station(socketserver.BaseRequestHandler):
    def read_request(self) -> str | None:
        request = b""
        while b"\r\n\r\n" not in request and len(request) < 8192:
            part = self.connection.recv(1024)
            if not part:
                return None
            request += part
        return request.decode("latin-1")

    def handle(self) -> None:
        self.connection = self.request
        try:
            if self.server.context is not None:
                self.connection = self.server.context.wrap_socket(self.request, server_side=True)
            request = self.read_request()
            if request is None:
                return
            path = request.split(" ", 2)[1] if " " in request else "/"
            print(f"GET {path}", flush=True)
            if path.startswith("/index.html"):
                self.send_page()
            else:
                self.send_stream("icy-metadata: 1" in request.lower())
        except (OSError, ssl.SSLError) as error:
            print(f"listener gone: {error.__class__.__name__}", flush=True)

    def send_page(self) -> None:
        head = f"HTTP/1.0 200 OK\r\nContent-Type: text/html\r\nContent-Length: {len(PAGE)}\r\n\r\n"
        self.connection.sendall(head.encode() + PAGE)

    def send_stream(self, with_titles: bool) -> None:
        args = self.server.args
        metaint = args.metaint if with_titles else 0
        head = [
            "HTTP/1.0 200 OK",
            f"Content-Type: {self.server.content_type}",
            f"icy-name: {args.name}",
            f"icy-br: {self.server.kbps}",
        ]
        if metaint:
            head.append(f"icy-metaint: {metaint}")
        self.connection.sendall(("\r\n".join(head) + "\r\n\r\n").encode())

        bytes_per_second = self.server.kbps * 1000 / 8
        burst = BURST_SECONDS * bytes_per_second
        started = time.monotonic()
        sent = 0
        until_title = metaint
        for chunk in audio_chunks(self.server.data, args.loop):
            while metaint and len(chunk) >= until_title:
                number = int((time.monotonic() - started) // args.title_seconds) + 1
                self.connection.sendall(chunk[:until_title] + title_block(f"Test song {number}"))
                sent += until_title
                chunk = chunk[until_title:]
                until_title = metaint
            self.connection.sendall(chunk)
            sent += len(chunk)
            until_title -= len(chunk)
            ahead = (sent - burst) / bytes_per_second - (time.monotonic() - started)
            if ahead > 0:
                time.sleep(ahead)


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True
    address_family = socket.AF_INET


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--file", required=True, type=pathlib.Path, help="the audio to send")
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--loop", action="store_true", help="start over at the end")
    parser.add_argument("--cert", help="serve HTTPS with this certificate")
    parser.add_argument("--key", help="and this key")
    parser.add_argument("--name", default="Test FM", help="the station's name")
    parser.add_argument("--metaint", type=int, default=16000, help="bytes between titles")
    parser.add_argument("--title-seconds", type=float, default=15.0)
    parser.add_argument("--kbps", type=int, help="pace; read from an MP3 if not given")
    args = parser.parse_args()
    if bool(args.cert) != bool(args.key):
        parser.error("--cert and --key go together")

    data = args.file.read_bytes()
    if not data:
        parser.error("the file is empty")
    kind = args.file.suffix.lower()
    with Server(("0.0.0.0", args.port), Station) as server:
        server.args = args
        server.data = data
        server.content_type = CONTENT_TYPES.get(kind, "application/octet-stream")
        server.kbps = args.kbps or (mp3_kbps(data) if kind == ".mp3" else None) or 128
        server.context = None
        if args.cert:
            server.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            server.context.load_cert_chain(args.cert, args.key)
        print(f"serving {args.file.name} at {server.kbps} kbit/s on port {args.port}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            return 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
