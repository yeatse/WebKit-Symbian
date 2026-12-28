#!/usr/bin/env python3
"""Puts SVG Tiny pictures into a MIF file, S60's container of scalable icons.

Usage: make-mif.py OUTPUT ICON.svg...
"""
import struct
import sys

FILE_SIGNATURE = 0x34232342  # "B##4"
ICON_SIGNATURE = 0x34232343  # "C##4"
HEADER_SIZE = 16
ICON_HEADER_SIZE = 32
TYPE_SVG = 1
DISPLAY_MODE = 6  # EColor16M
MASK_MODE = 4  # EGray256


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    icons = []
    for path in sys.argv[2:]:
        with open(path, "rb") as stream:
            data = stream.read()
        icons.append(struct.pack("<8I", ICON_SIGNATURE, 1, ICON_HEADER_SIZE, len(data),
                                 TYPE_SVG, DISPLAY_MODE, 0, MASK_MODE) + data)
    # A bitmap and a mask for each picture, both the same entry.
    position = HEADER_SIZE + 16 * len(icons)
    out = struct.pack("<4I", FILE_SIGNATURE, 2, HEADER_SIZE, 2 * len(icons))
    for icon in icons:
        out += struct.pack("<4I", position, len(icon), position, len(icon))
        position += len(icon)
    with open(sys.argv[1], "wb") as stream:
        stream.write(out + b"".join(icons))


if __name__ == "__main__":
    main()
