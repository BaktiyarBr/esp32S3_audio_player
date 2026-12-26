#!/usr/bin/env python3
"""Turn keys/update_pub.pem into the C array that the firmware verifies with."""
import sys

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec

BEGIN = b"-----BEGIN PUBLIC KEY-----"
PER_LINE = 8


def read_point(path: str) -> bytes:
    with open(path, "rb") as pem:
        text = pem.read()
    # Lines before the key (the test key marker) are not part of it.
    start = text.find(BEGIN)
    if start < 0:
        raise ValueError(f"{path}: not a PEM public key")
    key = serialization.load_pem_public_key(text[start:])
    if not isinstance(key, ec.EllipticCurvePublicKey) or key.curve.name != "secp256r1":
        raise ValueError(f"{path}: not an ECDSA P-256 public key")
    return key.public_bytes(serialization.Encoding.X962,
                            serialization.PublicFormat.UncompressedPoint)


def header(point: bytes) -> str:
    rows = [", ".join(f"0x{byte:02x}" for byte in point[i:i + PER_LINE])
            for i in range(0, len(point), PER_LINE)]
    body = ",\n    ".join(rows)
    return ("// Generated from keys/update_pub.pem. Do not edit.\n"
            "#pragma once\n\n#include <stdint.h>\n\n"
            f"static const uint8_t AKA_OTA_PUBKEY[{len(point)}] = {{\n    {body}}};\n")


def main(argv: list[str]) -> int:
    if len(argv) != 3:
        print("usage: pem_to_point.py <public.pem> <out.h>", file=sys.stderr)
        return 2
    try:
        text = header(read_point(argv[1]))
    except (OSError, ValueError) as error:
        print(f"pem_to_point: {error}", file=sys.stderr)
        return 1
    with open(argv[2], "w", encoding="ascii") as out:
        out.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
