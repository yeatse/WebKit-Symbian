#!/usr/bin/env python3
"""Gives an E32 image another UID3 and secure ID.

Usage: e32_identity.py IMAGE UID OUTPUT
"""
import struct
import sys

UID3 = 0x08
UID_CHECKSUM = 0x0C
HEADER_CRC = 0x14  # iHeaderCrc
CODE_OFFSET = 0x64  # iCodeOffset: the header's size
SECURE_ID = 0x80
CRC_INITIALISER = 0xC90FDAA2  # KImageCrcInitialiser, in place of the CRC


def header_crc(image):
    """Symbian's Mem::Crc32 of the header: reflected CRC-32 from zero, with no
    final complement, computed with the CRC field set to its initialiser."""
    header = bytearray(image[: struct.unpack_from("<I", image, CODE_OFFSET)[0]])
    struct.pack_into("<I", header, HEADER_CRC, CRC_INITIALISER)
    crc = 0
    for byte in header:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xEDB88320 if crc & 1 else 0)
    return crc


def uid_checksum(uids):
    """TCheckedUid's checksum: CRC-CCITT of the odd and of the even bytes."""
    crcs = [0, 0]
    for i in range(12):
        value = crcs[i % 2] ^ (uids[i] << 8)
        for _ in range(8):
            value = ((value << 1) ^ (0x1021 if value & 0x8000 else 0)) & 0xFFFF
        crcs[i % 2] = value
    return (crcs[1] << 16) | crcs[0]


def set_identity(image, uid):
    struct.pack_into("<I", image, UID3, uid)
    struct.pack_into("<I", image, SECURE_ID, uid)
    struct.pack_into("<I", image, UID_CHECKSUM, uid_checksum(image[:12]))
    struct.pack_into("<I", image, HEADER_CRC, header_crc(image))


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    with open(sys.argv[1], "rb") as stream:
        contents = bytearray(stream.read())
    if contents[0x10:0x14] != b"EPOC":
        sys.exit("e32_identity: not an E32 image")
    set_identity(contents, int(sys.argv[2], 0))
    with open(sys.argv[3], "wb") as stream:
        stream.write(contents)
