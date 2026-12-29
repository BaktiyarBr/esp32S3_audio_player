#!/usr/bin/env python3
"""Get a Last.fm session key for the player, on a computer.

You need an API account (https://www.last.fm/api/account/create). The script asks
for its key and shared secret (or reads LASTFM_API_KEY and LASTFM_API_SECRET),
sends you to Last.fm to allow the access, and prints what to type on the player's
serial console. The session key does not expire; treat it like a password.
"""
import argparse
import getpass
import hashlib
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request

API_URL = "https://ws.audioscrobbler.com/2.0/"
AUTH_PAGE = "https://www.last.fm/api/auth/"
TIMEOUT_S = 20
MAX_ANSWER = 65536


class AuthError(Exception):
    pass


def signed(params, secret):
    """The parameters with api_sig (and format, which is not signed)."""
    joined = "".join(f"{k}{v}" for k, v in sorted(params.items()))
    digest = hashlib.md5((joined + secret).encode()).hexdigest()
    return {**params, "api_sig": digest, "format": "json"}


def call(url, params, secret):
    data = urllib.parse.urlencode(signed(params, secret)).encode()
    try:
        with urllib.request.urlopen(url, data=data, timeout=TIMEOUT_S) as reply:
            answer = json.loads(reply.read(MAX_ANSWER))
    except urllib.error.HTTPError as error:
        try:
            answer = json.loads(error.read(MAX_ANSWER))
        except ValueError:
            raise AuthError(f"Last.fm answered {error.code}") from error
    except (urllib.error.URLError, OSError, ValueError) as error:
        raise AuthError(f"no usable answer from Last.fm: {error}") from error
    if "error" in answer:
        raise AuthError(f"Last.fm error {answer['error']}: {answer.get('message', '')}")
    return answer


def session_key(url, key, secret, wait=input):
    """The whole flow; `wait` returns once the user has allowed the access."""
    token = call(url, {"method": "auth.getToken", "api_key": key}, secret)["token"]
    query = urllib.parse.urlencode({"api_key": key, "token": token})
    wait(f"Open this page, allow the access, then press Enter:\n  {AUTH_PAGE}?{query}\n")
    answer = call(url, {"method": "auth.getSession", "api_key": key, "token": token}, secret)
    return answer["session"]["key"]


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--url", default=API_URL, help="for tests")
    args = parser.parse_args(argv)
    try:
        key = os.environ.get("LASTFM_API_KEY") or input("API key: ").strip()
        secret = os.environ.get("LASTFM_API_SECRET") or getpass.getpass("Shared secret: ").strip()
        if not key or not secret:
            raise AuthError("the API key and the shared secret are both needed")
        session = session_key(args.url, key, secret)
    except (AuthError, KeyError, TypeError) as error:
        print(f"lastfm_auth: {error}", file=sys.stderr)
        return 1
    except (KeyboardInterrupt, EOFError):
        return 1
    print("\nOn the player's serial console type these three lines "
          "(with your API key and shared secret):\n"
          "  settings set lastfm_key <API key>\n"
          "  settings set lastfm_secret <shared secret>\n"
          f"  settings set lastfm_session {session}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
