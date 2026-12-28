#!/usr/bin/env python3
"""Keeps BrowserEngine.dll, built from this facade with the Nokia Belle SDK,
which the CI does not have.

Usage: update.py BUILT.dll   takes a new build of the present sources
       update.py --check     fails if the sources are not those of the library
"""
import hashlib
from pathlib import Path
import re
import shutil
import struct
import sys

DIRECTORY = Path(__file__).resolve().parent
BROWSER = DIRECTORY.parents[1]
LIBRARY = DIRECTORY / "BrowserEngine.dll"
SOURCES = DIRECTORY / "sources.sha256"
MODULE_VERSION = 0x18  # of the E32 header


def digest():
    project = (BROWSER / "facade/facade.mmp").read_text()
    names = {name for line in re.findall(r"^SOURCE (.*)$", project, re.M) for name in line.split()}
    names |= {"facade.mmp", "browserengine.def", "ForwardedExports.inc"}
    headers = {path.name for part in ("client", "facade") for path in (BROWSER / part).glob("*.h")}
    result = hashlib.sha256()
    for path in sorted(path for part in ("client", "facade") for path in (BROWSER / part).iterdir()
                       if path.name in names | headers):
        result.update(path.relative_to(BROWSER).as_posix().encode() + b"\0")
        result.update(path.read_bytes().replace(b"\r\n", b"\n") + b"\0")
    return result.hexdigest()


def version():
    return re.search(r"^VERSION (\d+)\.(\d+)$", (BROWSER / "facade/facade.mmp").read_text(), re.M).groups()


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    checking = sys.argv[1] == "--check"
    image = (LIBRARY if checking else Path(sys.argv[1])).read_bytes()
    minor, major = struct.unpack_from("<HH", image, MODULE_VERSION)
    if image[0x10:0x14] != b"EPOC" or (str(major), "%04d" % minor) != version():
        sys.exit("The library is not the version that facade.mmp has")
    if checking:
        if SOURCES.read_text().split()[0] != digest():
            sys.exit("The sources of the facade changed: build it again and run update.py")
        return
    shutil.copyfile(sys.argv[1], LIBRARY)
    LIBRARY.chmod(0o644)
    SOURCES.write_text(digest() + "\n")


if __name__ == "__main__":
    main()
