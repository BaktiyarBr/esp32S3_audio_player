#!/usr/bin/env python3
"""A local stand-in for ListenBrainz and Last.fm, for tests of the scrobbler.

Point the player at it with `settings set scrobble_url http://<this computer>:8100`.
It prints every listen it receives. It never prints a token, key or signature.
"""
import argparse
import hashlib
import json
import ssl
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qsl, urlsplit

LB_PATH = "/1/submit-listens"
LASTFM_PATH = "/2.0/"
MAX_BODY = 1024 * 1024
NOT_SIGNED = ("api_sig", "format", "callback")


def say(text):
    print(f"{time.strftime('%H:%M:%S')} {text}", flush=True)


def signature(params, secret):
    """Last.fm's: names and values in the order of the names, then the secret."""
    joined = "".join(f"{k}{v}" for k, v in sorted(params.items()) if k not in NOT_SIGNED)
    return hashlib.md5((joined + secret).encode()).hexdigest()


def listens_of_lastfm(params):
    """The entries of a track.scrobble (indexed) or updateNowPlaying (not)."""
    if "artist" in params:
        return [(params.get("artist"), params.get("track"), params.get("album", ""), "")]
    found = []
    while f"artist[{len(found)}]" in params:
        i = len(found)
        found.append(tuple(params.get(f"{name}[{i}]", "")
                           for name in ("artist", "track", "album", "timestamp")))
    return found


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        say("connection dropped")  # not the traceback, which names the client

    def __init__(self, address, failures, status, secret):
        super().__init__(address, Handler)
        self.failures_left = failures
        self.failure_status = status
        self.secret = secret


class Handler(BaseHTTPRequestHandler):
    server_version = "fake-scrobble"
    timeout = 30

    def log_message(self, *args):
        """Quiet: the default log would print query strings."""

    def reply(self, status, answer):
        body = json.dumps(answer).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def read_body(self):
        length = int(self.headers.get("Content-Length", "0"))
        if length < 0 or length > MAX_BODY:
            raise ValueError("bad length")
        return self.rfile.read(length).decode("utf-8")

    def do_POST(self):
        path = urlsplit(self.path).path
        try:
            body = self.read_body()
            if self.server.failures_left > 0:
                self.server.failures_left -= 1
                say(f"failing on purpose status={self.server.failure_status}")
                self.reply(self.server.failure_status, {"error": 16, "message": "try later"})
            elif path == LB_PATH:
                self.listenbrainz(json.loads(body))
            elif path == LASTFM_PATH:
                self.lastfm(dict(parse_qsl(body, keep_blank_values=True)))
            else:
                self.reply(404, {"error": "not found"})
        except (ValueError, KeyError, TypeError) as error:
            say(f"bad request: {type(error).__name__}")
            self.reply(400, {"error": 6, "message": "bad request"})

    def listenbrainz(self, request):
        if not self.headers.get("Authorization", "").startswith("Token "):
            say("listenbrainz: no token")
            self.reply(401, {"code": 401, "error": "no token"})
            return
        kind = request["listen_type"]
        for listen in request["payload"]:
            track = listen["track_metadata"]
            say(f"listen service=lb type={kind} artist={track['artist_name']!r} "
                f"title={track['track_name']!r} album={track.get('release_name', '')!r} "
                f"at={listen.get('listened_at', '')}")
        say(f"received service=lb n={len(request['payload'])}")
        self.reply(200, {"status": "ok"})

    def lastfm(self, params):
        method = params.get("method", "")
        if self.server.secret and signature(params, self.server.secret) != params.get("api_sig"):
            say(f"lastfm: {method} signature bad")
            self.reply(403, {"error": 13, "message": "Invalid method signature supplied"})
            return
        checked = "ok" if self.server.secret else "unchecked"
        if method == "auth.getToken":
            self.reply(200, {"token": "fake-token"})
        elif method == "auth.getSession":
            self.reply(200, {"session": {"name": "tester", "key": "fake-session-key"}})
        elif method in ("track.scrobble", "track.updateNowPlaying"):
            found = listens_of_lastfm(params)
            for artist, title, album, at in found:
                say(f"listen service=lastfm method={method} artist={artist!r} "
                    f"title={title!r} album={album!r} at={at}")
            say(f"received service=lastfm n={len(found)} signature={checked}")
            self.reply(200, {"scrobbles": {"@attr": {"accepted": len(found), "ignored": 0}}})
        else:
            self.reply(400, {"error": 3, "message": "Invalid Method"})


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", type=int, default=8100)
    parser.add_argument("--bind", default="0.0.0.0", help="address to listen on")
    parser.add_argument("--fail", type=int, default=0, help="fail this many requests first")
    parser.add_argument("--status", type=int, default=500, help="the status of those")
    parser.add_argument("--secret", default="",
                        help="check Last.fm signatures with this (a made-up test secret)")
    parser.add_argument("--tls-cert", help="serve https with this certificate (PEM)")
    parser.add_argument("--tls-key", help="and its key")
    args = parser.parse_args(argv)
    with Server((args.bind, args.port), args.fail, args.status, args.secret) as server:
        if args.tls_cert:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(args.tls_cert, args.tls_key)
            # The handshake happens in the request's own thread, on first read.
            server.socket = context.wrap_socket(server.socket, server_side=True,
                                                do_handshake_on_connect=False)
        say(f"listening on port {args.port}{' with TLS' if args.tls_cert else ''}")
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
