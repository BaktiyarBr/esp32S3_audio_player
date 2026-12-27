#!/usr/bin/env python3
"""Sign a firmware image for the update from the SD card.

    sign_image.py <app.bin> <key.pem> -o <out.bin> [--board ID]

Writes <out.bin> (a copy of the image) and <out>.sig next to it. Copy both to
/update/ on the card as aka_walkman.bin and aka_walkman.sig. The .sig layout is
described in components/aka_ota/include/aka_ota_image.h; the version in it is
the one built into the image.
"""
import argparse
import os
import re
import struct
import sys

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils

BOARD_ID = "aka_walkman_v1"
MAGIC = b"AKSG"
FORMAT = 1
HEADER = struct.Struct("<4sHH16s32sI")
BOARD_BYTES = 16
VERSION_BYTES = 32
# esp_image_header_t and the first segment header, then esp_app_desc_t.
IMAGE_MAGIC = 0xE9
CHIP_ID_AT = 12
CHIP_ID_ESP32S3 = 9
APP_DESC_AT = 32
APP_DESC_MAGIC = 0xABCD5432
VERSION_AT = APP_DESC_AT + 16
# x.y or x.y.z, as aka_ota_version_newer() reads it.
VERSION_FORM = re.compile(r"v?\d{1,6}\.\d{1,6}(\.\d{1,6})?([-+].*)?")
TEST_KEY_MARKER = b"AKA TEST KEY"
KEY_BEGIN = b"-----BEGIN"


def image_version(image: bytes) -> str:
    if len(image) < VERSION_AT + VERSION_BYTES or image[0] != IMAGE_MAGIC:
        raise ValueError("not an ESP application image")
    if struct.unpack_from("<H", image, CHIP_ID_AT)[0] != CHIP_ID_ESP32S3:
        raise ValueError("not an ESP32-S3 image")
    if struct.unpack_from("<I", image, APP_DESC_AT)[0] != APP_DESC_MAGIC:
        raise ValueError("no application description in the image")
    text = image[VERSION_AT:VERSION_AT + VERSION_BYTES].split(b"\0")[0].decode("ascii")
    if not VERSION_FORM.fullmatch(text):
        raise ValueError(f"the image has version '{text}', not x.y.z: build it with "
                         "AKA_VERSION=x.y.z (docs/ota.md)")
    return text


def load_key(path: str) -> ec.EllipticCurvePrivateKey:
    with open(path, "rb") as pem:
        text = pem.read()
    if TEST_KEY_MARKER in text:
        print("sign_image: WARNING: signing with a TEST key, which is not secret",
              file=sys.stderr)
    start = text.find(KEY_BEGIN)
    if start < 0:
        raise ValueError(f"{path}: not a PEM private key")
    key = serialization.load_pem_private_key(text[start:], password=None)
    if not isinstance(key, ec.EllipticCurvePrivateKey) or key.curve.name != "secp256r1":
        raise ValueError(f"{path}: not an ECDSA P-256 key")
    return key


def make_sig(image: bytes, key: ec.EllipticCurvePrivateKey, version: str,
             board: str) -> bytes:
    if not 0 < len(board.encode("ascii")) <= BOARD_BYTES:
        raise ValueError(f"the board id is 1..{BOARD_BYTES} characters")
    header = HEADER.pack(MAGIC, FORMAT, HEADER.size, board.encode("ascii"),
                         version.encode("ascii"), len(image))
    der = key.sign(header + image, ec.ECDSA(hashes.SHA256()))
    r, s = utils.decode_dss_signature(der)
    return header + r.to_bytes(32, "big") + s.to_bytes(32, "big")


def sign(image_path: str, key_path: str, out_path: str, board: str) -> tuple[str, str, str]:
    with open(image_path, "rb") as source:
        image = source.read()
    version = image_version(image)
    sig = make_sig(image, load_key(key_path), version, board)
    stem, extension = os.path.splitext(out_path)
    if extension != ".bin":
        stem, out_path = out_path, out_path + ".bin"
    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "wb") as out:
        out.write(image)
    with open(stem + ".sig", "wb") as out:
        out.write(sig)
    return out_path, stem + ".sig", version


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Sign a firmware update image.")
    parser.add_argument("image", help="the application image, build/aka_walkman.bin")
    parser.add_argument("key", help="the ECDSA P-256 private key (PEM)")
    parser.add_argument("-o", "--out", required=True, help="where to write <name>.bin")
    parser.add_argument("--board", default=BOARD_ID, help="board id (default %(default)s)")
    args = parser.parse_args(argv)
    try:
        written, sig, version = sign(args.image, args.key, args.out, args.board)
    except (OSError, ValueError, TypeError) as error:
        print(f"sign_image: {error}", file=sys.stderr)
        return 1
    print(f"sign_image: version={version} board={args.board} -> {written}, {sig}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
