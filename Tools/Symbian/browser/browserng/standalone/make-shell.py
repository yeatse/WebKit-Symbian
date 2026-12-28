#!/usr/bin/env python3
"""Copies the phone's own browser as a program of its own, for the standalone
package: make-shell.py ROM_Z_DRIVE OUTPUT_DIRECTORY

The input is the Z: drive of the user's own Nokia 808 (or a dump of it). The
copy has its own UID, and with it its own settings, cookies and history; it
imports BrowserWebKit.dll where the original imports BrowserEngine.dll. Nothing
of the phone's browser changes, and none of its files belong in this repository.

Writes wkbrowser.exe, e1a5c004.txt (its settings repository) and the pictures
of its splash screen.
"""
import pathlib
import struct
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[3] / "scripts"))
from e32_identity import set_identity

ROM_UID = 0x10008D39
OWN_UID = 0xE1A5C004
ROM_IMPORT = b"browserengine{"
OWN_IMPORT = b"browserwebkit{"
# UID3, the secure ID, two literals in code and one constant for each source
# file that opens the browser's settings.
UID_COUNT = 20

# The browser looks for its resources by its own name and drive; the functions
# that tell them are replaced by BrowserWebKit.dll's (Exports.cpp).
REDIRECTIONS = [
    (("eikcore", 299), ("browserwebkit", 87)),  # CEikApplication::ResourceFileName()
    (("apparc", 135), ("browserwebkit", 88)),  # CApaApplication::DllName()
]

COMPRESSION_BYTE_PAIR = 0x102822AA
COMPRESSION = 0x1C
CODE_OFFSET = 0x64
IMPORT_OFFSET = 0x6C
DLL_COUNT = 0x54
UNCOMPRESSED_SIZE = 0x7C


def expand_page(data):
    """One page of Symbian's byte-pair compression."""
    first = list(range(256))
    second = [0] * 256
    count, position, marker = data[0], 1, -1
    if count:
        marker, position = data[1], 2
        first[marker] = ~marker & 255
        if count < 32:
            for _ in range(count):
                byte, first[byte], second[byte] = data[position], data[position + 1], data[position + 2]
                position += 3
        else:
            mask = data[position:position + 32]
            position += 32
            for byte in range(256):
                if mask[byte >> 3] >> (byte & 7) & 1:
                    first[byte], second[byte] = data[position], data[position + 1]
                    position += 2
    out = bytearray()
    while position < len(data):
        byte = data[position]
        position += 1
        if byte == marker:
            out.append(data[position])
            position += 1
            continue
        stack = [byte]
        while stack:
            byte = stack.pop()
            if first[byte] == byte:
                out.append(byte)
            else:
                stack += [second[byte], first[byte]]
    return out


def expand(image):
    compression = struct.unpack_from("<I", image, COMPRESSION)[0]
    if not compression:
        return bytearray(image)
    if compression != COMPRESSION_BYTE_PAIR:
        sys.exit(f"make-shell: unknown compression {compression:#x}")
    position = struct.unpack_from("<I", image, CODE_OFFSET)[0]
    out = bytearray(image[:position])
    # The code, then everything after it.
    while position + 10 <= len(image):
        _, size, pages = struct.unpack_from("<IIH", image, position)
        sizes = struct.unpack_from(f"<{pages}H", image, position + 10)
        position += 10 + 2 * pages
        part = bytearray()
        for page in sizes:
            part += expand_page(image[position:position + page])
            position += page
        if len(part) != size:
            sys.exit("make-shell: the image does not expand to its size")
        out += part
    if len(out) != struct.unpack_from("<I", image, CODE_OFFSET)[0] + struct.unpack_from("<I", image, UNCOMPRESSED_SIZE)[0]:
        sys.exit("make-shell: the image is not complete")
    struct.pack_into("<I", out, COMPRESSION, 0)
    struct.pack_into("<I", out, UNCOMPRESSED_SIZE, 0)
    return out


def redirect_import(image, original, replacement):
    """Has one import come from another imported library."""
    code = struct.unpack_from("<I", image, CODE_OFFSET)[0]
    start = struct.unpack_from("<I", image, IMPORT_OFFSET)[0]
    position = start + 4
    libraries = []
    for _ in range(struct.unpack_from("<I", image, DLL_COUNT)[0]):
        name, count = struct.unpack_from("<II", image, position)
        text = image[start + name:image.index(0, start + name)].decode("ascii")
        places = list(struct.unpack_from(f"<{count}I", image, position + 8))
        libraries.append((text.split("{")[0], name, places))
        position += 8 + 4 * count
    by_name = {library: places for library, _, places in libraries}
    places = [i for i in by_name[original[0]] if struct.unpack_from("<I", image, code + i)[0] == original[1]]
    if len(places) != 1:
        sys.exit(f"make-shell: {len(places)} imports of {original} instead of one")
    by_name[original[0]].remove(places[0])
    by_name[replacement[0]].append(places[0])
    by_name[replacement[0]].sort()
    struct.pack_into("<I", image, code + places[0], replacement[1])
    # The same number of entries: the section keeps its size.
    position = start + 4
    for _, name, places in libraries:
        struct.pack_into(f"<{2 + len(places)}I", image, position, name, len(places), *places)
        position += 8 + 4 * len(places)


def make_program(image):
    if image[0x10:0x14] != b"EPOC":
        sys.exit("make-shell: browserng.exe is not an E32 image")
    image = expand(image)
    places = [i for i in range(0, len(image) - 3, 4) if struct.unpack_from("<I", image, i)[0] == ROM_UID]
    if len(places) != UID_COUNT:
        sys.exit(f"make-shell: {len(places)} UIDs instead of {UID_COUNT}: another version of the browser")
    for place in places:
        struct.pack_into("<I", image, place, OWN_UID)
    if image.count(ROM_IMPORT) != 1:
        sys.exit("make-shell: the browser does not import BrowserEngine.dll")
    image = image.replace(ROM_IMPORT, OWN_IMPORT)
    for original, replacement in REDIRECTIONS:
        redirect_import(image, original, replacement)
    set_identity(image, OWN_UID)
    return image


def find(root, path):
    """A ROM dump's file, whatever the case of its names."""
    for name in path.split("/"):
        root = next((entry for entry in root.iterdir() if entry.name.lower() == name), None)
        if root is None:
            sys.exit(f"make-shell: the ROM has no {path}")
    return root


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    rom, output = map(pathlib.Path, sys.argv[1:])
    output.mkdir(parents=True, exist_ok=True)
    (output / "wkbrowser.exe").write_bytes(make_program(find(rom, "sys/bin/browserng.exe").read_bytes()))
    settings = find(rom, "private/10202be9/10008d39.txt").read_bytes().decode("utf-16")
    if settings.count("0x10008D39") != 1:
        sys.exit("make-shell: unexpected settings repository")
    settings = settings.replace("0x10008D39", f"0x{OWN_UID:08X}")
    (output / f"{OWN_UID:08x}.txt").write_bytes(b"\xff\xfe" + settings.encode("utf-16-le"))
    for size in ("360x640", "640x360"):
        picture = find(rom, f"resource/splashscreen/10008d39_{size}_v1.mbm")
        (output / f"{OWN_UID:08x}_{size}_v1.mbm").write_bytes(picture.read_bytes())


if __name__ == "__main__":
    main()
