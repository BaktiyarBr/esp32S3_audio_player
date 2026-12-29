#!/usr/bin/env python3
"""A small stand-in for a Music Player Daemon, for testing the player's MPD mode.

Speaks the part of the MPD protocol that the player uses on one port and serves
one MP3 file as MPD's HTTP stream (/mpd.mp3) on another, only while it "plays".

    fake_mpd.py                          serve on 127.0.0.1:6600 and :8000
    fake_mpd.py --bind 0.0.0.0           for a player on the home network
    fake_mpd.py --port 0 --print-port    any free port, printed on stdout
    fake_mpd.py --test                   start it and run the host tests

--test uses the server named by AKA_TEST_MPD (host or host:port) instead of the
fake one, if that is set. Those tests only read from it.

Passwords and clients' addresses are never printed.
"""

import argparse
import itertools
import os
import pathlib
import shutil
import socket
import socketserver
import subprocess
import sys
import tempfile
import threading
import time

VERSION = "0.23.5"
HERE = pathlib.Path(__file__).resolve().parent
HOST_TESTS = HERE.parent / "tests" / "host"
TEST_TARGETS = ("aka_mpd__test_proto", "aka_mpd__test_core", "aka_mpd__test_net",
                "aka_mpd__test_flac_join",
                "aka_screen_mpd__test_mpd_screen")
TEST_PATTERN = r"^(aka_mpd|aka_screen_mpd)\."
ACK_ARG, ACK_PASSWORD, ACK_PERMISSION, ACK_UNKNOWN, ACK_NO_EXIST = 2, 3, 4, 5, 50
STREAM_PATHS = ("/mpd.mp3", "/")
KBPS = 128
CHUNK = 2048
BURST_SECONDS = 3
SONG_SECONDS = 200.0


def song(artist, album, title, seconds=SONG_SECONDS):
    path = "/".join(part.replace("/", "_") for part in (artist, album, title))
    return {"file": path + ".mp3", "Artist": artist, "Album": album, "Title": title,
            "duration": seconds}


def library():
    """Names with quotes, a backslash and other scripts, and lists over a page."""
    odd = 'Guns N\' "Roses"'
    songs = [song(odd, "Appetite", "Welcome"), song(odd, "Appetite", "Paradise City"),
             song(odd, 'Use Your "Illusion" \\ I', "November Rain"),
             song("Björk", "Début", "Human Behaviour"),
             song("坂本龍一", "音楽", "戦場のメリークリスマス")]
    songs += [song("Long Album", "Sixty", f"Track {number:02d}") for number in range(1, 61)]
    songs += [song(f"Artist {number:03d}", "Only", "One") for number in range(1, 121)]
    songs.append({"file": "loose/untagged.mp3", "duration": SONG_SECONDS})
    return songs


class Ack(Exception):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code
        self.message = message


class Player:
    """The queue and what plays of it. Every change is counted for `idle`."""

    def __init__(self, songs):
        self.songs = songs
        self.queue = []
        self.ids = itertools.count(1)
        self.state = "stop"
        self.pos = -1
        self.base = 0.0
        self.since = 0.0
        self.volume = 40
        self.changes = {"playlist": 0, "player": 0, "mixer": 0}
        self.changed = threading.Condition(threading.RLock())

    def touch(self, *what):
        with self.changed:
            for name in what:
                self.changes[name] += 1
            self.changed.notify_all()

    def elapsed(self):
        running = time.monotonic() - self.since if self.state == "play" else 0.0
        return self.base + running

    def advance(self):
        """Goes on to the next song when one is over."""
        with self.changed:
            if self.state != "play" or self.elapsed() < self.queue[self.pos][1]["duration"]:
                return
            if self.pos + 1 < len(self.queue):
                self.start(self.pos + 1)
            else:
                self.stop()

    def start(self, pos):
        if not 0 <= pos < len(self.queue):
            raise Ack(ACK_ARG, "Bad song index")
        self.pos, self.state, self.base, self.since = pos, "play", 0.0, time.monotonic()
        self.touch("player")

    def pause(self, on):
        if self.state == "stop":
            return
        self.base = self.elapsed()
        self.since = time.monotonic()
        self.state = "pause" if on else "play"
        self.touch("player")

    def stop(self):
        self.state, self.base = "stop", 0.0
        self.touch("player")

    def seek(self, seconds):
        if self.state == "stop":
            raise Ack(ACK_ARG, "Not playing")
        self.base, self.since = max(0.0, seconds), time.monotonic()
        self.touch("player")

    def add(self, songs):
        self.queue = self.queue + [(next(self.ids), entry) for entry in songs]
        self.touch("playlist")

    def clear(self):
        self.queue = []
        self.pos = -1
        self.stop()
        self.touch("playlist")

    def set_volume(self, volume):
        self.volume = max(0, min(100, volume))
        self.touch("mixer")


def split(line):
    """The words of a command line, quoted ones with their escapes."""
    words, word, quoted, escaped, started = [], "", False, False, False
    for char in line:
        if escaped:
            word, escaped = word + char, False
        elif quoted and char == "\\":
            escaped = True
        elif char == '"':
            quoted, started = not quoted, True
        elif char in " \t" and not quoted:
            if started:
                words.append(word)
            word, started = "", False
        else:
            word, started = word + char, True
    if quoted or escaped:
        raise Ack(ACK_ARG, "Invalid unquoted character")
    if started:
        words.append(word)
    return words


def song_lines(entry, extra=()):
    lines = [f"file: {entry['file']}"]
    lines += [f"{tag}: {entry[tag]}" for tag in ("Artist", "Album", "Title") if tag in entry]
    lines.append(f"duration: {entry['duration']:.3f}")
    return lines + list(extra)


def take_window(words):
    """(words without "window a:b", a slice)."""
    if len(words) >= 2 and words[-2] == "window":
        start, _, end = words[-1].partition(":")
        return words[:-2], slice(int(start), int(end) if end else None)
    return words, slice(None)


def matching(songs, pairs, contains=False):
    if not pairs or len(pairs) % 2:
        raise Ack(ACK_ARG, "Incorrect arguments")
    found = songs
    for tag, value in zip(pairs[::2], pairs[1::2]):
        if contains and tag == "any":
            needle = value.lower()
            found = [s for s in found if any(needle in str(v).lower() for v in s.values())]
            continue
        key = {"artist": "Artist", "album": "Album", "title": "Title"}.get(tag.lower())
        if key is None:
            raise Ack(ACK_ARG, "Unknown filter type")
        found = [s for s in found if s.get(key, "") == value]
    return found


def cmd_list(player, words):
    tags = {"artist": "Artist", "album": "Album"}
    if not words or words[0].lower() not in tags:
        raise Ack(ACK_ARG, "Unknown tag type")
    key = tags[words[0].lower()]
    songs = matching(player.songs, words[1:]) if len(words) > 1 else player.songs
    return [f"{key}: {name}" for name in sorted({s.get(key, "") for s in songs})]


def cmd_find(player, words, contains=False):
    words, window = take_window(words)
    found = matching(player.songs, words, contains)[window]
    return [line for entry in found for line in song_lines(entry)]


def cmd_status(player, _words):
    lines = [f"volume: {player.volume}", "repeat: 0", "random: 0",
             f"playlistlength: {len(player.queue)}", f"state: {player.state}"]
    if 0 <= player.pos < len(player.queue):
        ident, entry = player.queue[player.pos]
        lines += [f"song: {player.pos}", f"songid: {ident}"]
        if player.state != "stop":
            lines += [f"elapsed: {player.elapsed():.3f}",
                      f"duration: {entry['duration']:.3f}", "audio: 44100:16:2"]
    return lines


def cmd_currentsong(player, _words):
    if not 0 <= player.pos < len(player.queue):
        return []
    ident, entry = player.queue[player.pos]
    return song_lines(entry, (f"Pos: {player.pos}", f"Id: {ident}"))


def by_uri(player, uri):
    found = [s for s in player.songs if s["file"] == uri or s["file"].startswith(uri + "/")]
    if not found:
        raise Ack(ACK_NO_EXIST, "No such directory")
    return found


def number(words, index=0):
    try:
        return int(words[index])
    except (IndexError, ValueError):
        raise Ack(ACK_ARG, "Integer expected") from None


def cmd_play(player, words):
    if words:
        player.start(number(words))
    elif player.state == "pause":
        player.pause(False)
    elif player.queue:
        player.start(max(player.pos, 0))
    return []


def cmd_playid(player, words):
    ident = number(words)
    for pos, (other, _) in enumerate(player.queue):
        if other == ident:
            player.start(pos)
            return []
    raise Ack(ACK_NO_EXIST, "No such song")


def cmd_step(player, by):
    if player.state == "stop":
        raise Ack(55, "Not playing")
    if 0 <= player.pos + by < len(player.queue):
        player.start(player.pos + by)
    elif by > 0:
        player.stop()
    return []


def cmd_addid(player, words):
    player.add(by_uri(player, words[0])[:1])
    return [f"Id: {player.queue[-1][0]}"]


def done(action, *args):
    action(*args)
    return []


COMMANDS = {
    "ping": lambda p, w: [],
    "status": cmd_status,
    "currentsong": cmd_currentsong,
    "list": cmd_list,
    "find": cmd_find,
    "search": lambda p, w: cmd_find(p, w, contains=True),
    "findadd": lambda p, w: done(p.add, matching(p.songs, w)),
    "add": lambda p, w: done(p.add, by_uri(p, w[0] if w else "")),
    "addid": cmd_addid,
    "clear": lambda p, w: done(p.clear),
    "play": cmd_play,
    "playid": cmd_playid,
    "pause": lambda p, w: done(p.pause, number(w) == 1 if w else p.state == "play"),
    "stop": lambda p, w: done(p.stop),
    "next": lambda p, w: cmd_step(p, 1),
    "previous": lambda p, w: cmd_step(p, -1),
    "seekcur": lambda p, w: done(p.seek, float(w[0])),
    "setvol": lambda p, w: done(p.set_volume, number(w)),
}


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, address, handler, player, **settings):
        super().__init__(address, handler)
        self.player = player
        self.settings = settings


class Control(socketserver.StreamRequestHandler):
    """One client of the protocol port."""

    # No read-ahead: `idle` watches the socket for the `noidle` that may already
    # be on its way behind it.
    rbufsize = 0

    def send(self, lines):
        self.wfile.write("".join(line + "\n" for line in lines).encode())
        self.wfile.flush()

    def handle(self):
        try:
            self.send([f"OK MPD {VERSION}"])
            self.serve()
        except (ConnectionError, ValueError):
            pass

    def serve(self):
        player = self.server.player
        password = self.server.settings["password"]
        allowed = not password
        seen = dict(player.changes)
        for raw in self.rfile:
            line = raw.decode(errors="replace").rstrip("\r\n")
            try:
                words = split(line)
                if not words:
                    raise Ack(ACK_UNKNOWN, "No command given")
                name, args = words[0], words[1:]
                if name == "password":
                    allowed = args[:1] == [password] or not password
                    if not allowed:
                        raise Ack(ACK_PASSWORD, "incorrect password")
                    self.send(["OK"])
                    continue
                if not self.server.settings["quiet"]:
                    print(f"fake_mpd: {line}", flush=True)
                if not allowed:
                    raise Ack(ACK_PERMISSION, f'you don\'t have permission for "{name}"')
                if name == "idle":
                    seen = self.idle(seen, args)
                    continue
                if name == "noidle":
                    continue
                if name not in COMMANDS:
                    raise Ack(ACK_UNKNOWN, f'unknown command "{name}"')
                with player.changed:
                    player.advance()
                    reply = COMMANDS[name](player, args)
                self.send(reply + ["OK"])
            except Ack as ack:
                verb = line.split(" ", 1)[0]
                self.send([f"ACK [{ack.code}@0] {{{verb}}} {ack.message}"])

    def idle(self, seen, wanted):
        """Waits for a change or `noidle`; returns what has been reported."""
        player = self.server.player
        while True:
            player.advance()
            changed = [name for name, count in player.changes.items()
                       if count != seen.get(name) and (not wanted or name in wanted)]
            if changed:
                self.send([f"changed: {name}" for name in changed] + ["OK"])
                return dict(player.changes)
            self.connection.settimeout(0.05)
            try:
                waiting = self.connection.recv(1, socket.MSG_PEEK)
            except TimeoutError:
                continue
            finally:
                self.connection.settimeout(None)
            if not waiting:
                raise ConnectionError("closed")
            if self.rfile.readline().strip() != b"noidle":
                raise ConnectionError("only noidle may come while idle")
            self.send(["OK"])
            return seen


class Stream(socketserver.StreamRequestHandler):
    """One listener of the HTTP output: the file over and over, at its pace."""

    def handle(self):
        try:
            request = self.rfile.readline().split()
            while self.rfile.readline().strip():
                pass
            self.serve(request[1].decode() if len(request) > 1 else "")
        except (ConnectionError, BrokenPipeError):
            pass

    def serve(self, path):
        player = self.server.player
        data = self.server.settings["data"]
        if path not in STREAM_PATHS or player.state != "play":
            self.wfile.write(b"HTTP/1.1 503 Service Unavailable\r\n"
                             b"Content-Length: 0\r\nConnection: close\r\n\r\n")
            return
        if not self.server.settings["quiet"]:
            print("fake_mpd: stream listener", flush=True)
        self.wfile.write(b"HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\n"
                         b"Connection: close\r\n\r\n")
        rate = KBPS * 1000 // 8
        start = time.monotonic() - BURST_SECONDS
        sent = at = 0
        while player.state == "play":
            if sent > (time.monotonic() - start) * rate:
                time.sleep(0.02)
                player.advance()
                continue
            chunk = data[at:at + CHUNK]
            self.wfile.write(chunk)
            sent += len(chunk)
            at = (at + len(chunk)) % len(data)


def quiet_mp3():
    """Ten seconds of a soft tone (-26 dBFS), made with ffmpeg."""
    if shutil.which("ffmpeg") is None:
        sys.exit("fake_mpd: ffmpeg is needed to make the test tone; or give --mp3")
    with tempfile.TemporaryDirectory() as folder:
        out = pathlib.Path(folder) / "tone.mp3"
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i",
                        "sine=frequency=440:sample_rate=44100:duration=10",
                        "-af", "volume=0.4", "-ac", "2", "-b:a", f"{KBPS}k",
                        "-write_xing", "0", "-id3v2_version", "0", str(out)], check=True)
        return out.read_bytes()


def start(bind, port, http_port, password="", data=b"", quiet=False):
    """Both servers in threads; returns (player, control, stream)."""
    player = Player(library())
    control = Server((bind, port), Control, player, password=password, quiet=quiet)
    stream = Server((bind, http_port), Stream, player, data=data, quiet=quiet)
    for server in (control, stream):
        threading.Thread(target=server.serve_forever, daemon=True).start()
    return player, control, stream


def run_tests(build):
    """Builds and runs the host tests of the MPD mode against a server."""
    environment = dict(os.environ)
    server = environment.get("AKA_TEST_MPD")
    if not server:
        _, control, _ = start("127.0.0.1", 0, 0, quiet=True)
        environment["AKA_MPD_FAKE"] = f"127.0.0.1:{control.server_address[1]}"
    commands = (
        ["cmake", "-S", str(HOST_TESTS), "-B", str(build)],
        ["cmake", "--build", str(build), "-j4", "--target", *TEST_TARGETS],
        ["ctest", "--test-dir", str(build), "--output-on-failure", "-R", TEST_PATTERN],
    )
    for command in commands:
        if subprocess.run(command, env=environment).returncode != 0:
            return 1
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--bind", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=6600)
    parser.add_argument("--http-port", type=int, default=8000)
    parser.add_argument("--password", default="")
    parser.add_argument("--mp3", type=pathlib.Path, help="the file the stream plays")
    parser.add_argument("--print-port", action="store_true")
    parser.add_argument("--quiet", action="store_true")
    parser.add_argument("--test", action="store_true")
    args = parser.parse_args()
    if args.test:
        default = pathlib.Path(tempfile.gettempdir()) / "host-build-mpd"
        return run_tests(default)
    data = args.mp3.read_bytes() if args.mp3 else b"" if args.print_port else quiet_mp3()
    _, control, stream = start(args.bind, args.port, 0 if args.print_port else args.http_port,
                               args.password, data, args.quiet or args.print_port)
    if args.print_port:
        print(control.server_address[1], flush=True)
    else:
        print(f"fake_mpd: protocol port {control.server_address[1]}, "
              f"stream port {stream.server_address[1]} path /mpd.mp3", flush=True)
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
