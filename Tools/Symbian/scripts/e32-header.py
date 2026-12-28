#!/usr/bin/env python3
"""Sets memory limits, versions and an optional floating-point requirement in
an E32 image.

Usage: e32-header.py IMAGE HEAP_MIN HEAP_MAX STACK [--fpu=vfpv2]
                     [--version=MAJOR.MINOR] [--import-version=DLL=MAJOR]...
                     [--capabilities=MASK]

The SDK image flow writes the EKA2 defaults (4 KB to 1 MB heap, 64 KB stack),
far too small for JavaScriptCore. The header CRC is updated afterwards: a
phone's loader and installer reject an image whose header CRC does not match
(EKA2L1 does not check it).

The SDK also names imported DLLs without a version. A phone's loader reads that
as version 0.0, and then checks the imports against the library in ROM. That
check looks at the entry after each imported one (CheckRomExports in
sf_lepoc.cpp), so a hole there fails the load with KErrNotSupported. With the
library's own major version there is no such check.
"""
import argparse
import re
import struct

from e32_identity import CODE_OFFSET, HEADER_CRC, header_crc

HEAP_SIZE_MIN = 0x38  # iHeapSizeMin, then iHeapSizeMax and iStackSize
MODULE_VERSION = 0x18  # iModuleVersion
IMAGE_FLAGS = 0x2C  # iFlags
HARDWARE_FLOATING_POINT_MASK = 0x00F00000
HARDWARE_FLOATING_POINT_VFPV2 = 0x00100000
IMPORT_OFFSET = 0x6C  # iImportOffset, then iCodeRelocOffset and iDataRelocOffset
DLL_COUNT = 0x54  # iDllRefTableCount
COMPRESSION = 0x1C  # iCompressionType
CAPABILITIES = 0x88  # the low word of iS.iCaps
UNCOMPRESSED_SIZE = 0x7C  # iUncompressedSize
# Major versions other than Symbian's usual 10: the Open C libraries.
IMPORT_VERSIONS = {name: 1 for name in ("libc", "libm", "libpthread", "libdl")}


def version_imports(image, versions):
    """Rewrites the import section with names such as euser{000a0000}.dll."""
    start, *relocations = struct.unpack_from("<III", image, IMPORT_OFFSET)
    if not start:
        return image
    size = struct.unpack_from("<I", image, start)[0]
    if any(0 < offset < start + size for offset in relocations):
        raise ValueError("sections follow the imports in an unknown order")
    section = image[start:start + size]
    blocks = bytearray()
    names = []
    position = 4
    for _ in range(struct.unpack_from("<I", image, DLL_COUNT)[0]):
        name, count = struct.unpack_from("<II", section, position)
        end = position + 8 + 4 * count
        names.append((len(blocks), section[name:section.index(0, name)].decode("ascii")))
        blocks += section[position:end]
        position = end
    strings = bytearray()
    for block, name in names:
        struct.pack_into("<I", blocks, block, 4 + len(blocks) + len(strings))
        plain = re.fullmatch(r"([^{}\[\]]+)\.dll", name, re.IGNORECASE)
        if plain:
            name = "%s{%04x0000}.dll" % (plain[1], versions.get(plain[1].lower(), 10))
        strings += name.encode("ascii") + b"\0"
    strings += bytes(-len(strings) % 4)
    section = struct.pack("<I", 4 + len(blocks) + len(strings)) + blocks + strings
    growth = len(section) - size
    for index, offset in enumerate(relocations):
        if offset:
            struct.pack_into("<I", image, IMPORT_OFFSET + 4 + 4 * index, offset + growth)
    uncompressed = struct.unpack_from("<I", image, UNCOMPRESSED_SIZE)[0]
    if uncompressed:
        struct.pack_into("<I", image, UNCOMPRESSED_SIZE, uncompressed + growth)
    return image[:start] + section + image[start + size:]


def import_version(value):
    name, major = value.split("=")
    return name.lower(), int(major)


def module_version(value):
    major, minor = value.split(".")
    return int(major) << 16 | int(minor)


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("image")
for name in ("heap_min", "heap_max", "stack"):
    parser.add_argument(name, type=lambda value: int(value, 0))
parser.add_argument("--fpu", choices=("vfpv2",), help="declare the image's hardware FP requirement")
parser.add_argument("--version", type=module_version, metavar="MAJOR.MINOR", help="the image's own version")
parser.add_argument("--import-version", type=import_version, action="append", default=[],
                    metavar="DLL=MAJOR", help="the major version of an imported DLL")
parser.add_argument("--capabilities", type=lambda value: int(value, 0), help="a bit per TCapability")
args = parser.parse_args()
path = args.image
image = bytearray(open(path, "rb").read())
if len(image) < CODE_OFFSET + 4 or image[0x10:0x14] != b"EPOC":
    parser.error(f"{path}: not an E32 image")
header_size = struct.unpack_from("<I", image, CODE_OFFSET)[0]
if not CODE_OFFSET + 4 <= header_size <= len(image):
    parser.error(f"{path}: invalid E32 header size")
struct.pack_into("<III", image, HEAP_SIZE_MIN, args.heap_min, args.heap_max, args.stack)
if args.version:
    struct.pack_into("<I", image, MODULE_VERSION, args.version)
if args.capabilities is not None:
    struct.pack_into("<I", image, CAPABILITIES, args.capabilities)
if args.fpu == "vfpv2":
    # The ARMv6 engine and generated JIT code use VFPv2 with base AAPCS.
    # Static-library attributes can be absent from the final ELF, and JIT
    # instructions have no ELF attributes at all, so declare this explicitly.
    flags = struct.unpack_from("<I", image, IMAGE_FLAGS)[0]
    flags = (flags & ~HARDWARE_FLOATING_POINT_MASK) | HARDWARE_FLOATING_POINT_VFPV2
    struct.pack_into("<I", image, IMAGE_FLAGS, flags)
if struct.unpack_from("<I", image, COMPRESSION)[0]:
    parser.error(f"{path}: compressed")
image = version_imports(image, {**IMPORT_VERSIONS, **dict(args.import_version)})
struct.pack_into("<I", image, HEADER_CRC, header_crc(image))
open(path, "wb").write(image)
