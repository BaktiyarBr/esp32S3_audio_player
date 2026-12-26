#!/usr/bin/env python3
"""Write an initial otadata image that makes the bootloader start ota_0."""
import binascii
import struct
import sys

SECTOR_SIZE = 0x1000
OTADATA_SIZE = 2 * SECTOR_SIZE
OTA0_SEQ = 1
ERASED_STATE = 0xFFFFFFFF


def build_image():
    seq = struct.pack("<I", OTA0_SEQ)
    crc = binascii.crc32(seq, 0xFFFFFFFF) & 0xFFFFFFFF
    # esp_ota_select_entry_t: ota_seq, seq_label[20], ota_state, crc
    entry = seq + b"\xff" * 20 + struct.pack("<II", ERASED_STATE, crc)
    return entry + b"\xff" * (OTADATA_SIZE - len(entry))


def main(argv):
    if len(argv) != 2:
        print("usage: make_otadata.py <output.bin>", file=sys.stderr)
        return 2
    with open(argv[1], "wb") as out:
        out.write(build_image())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
