#!/usr/bin/env python3
"""Build the packages and check their metadata and installed files."""

import argparse
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile

SYMBIAN = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("sis_fields", SYMBIAN / "scripts/sis_fields.py")
sis = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(sis)
sys.path.insert(0, str(SYMBIAN / "scripts"))
from e32_identity import header_crc

PROGRAMS = ("brwebkit", "browser", "brwebkitsetup")


def payload(entries, kind):
    return next(value for tag, value, _ in entries if tag == kind)


def program(name):
    """An E32 image: a header, two pages and a bit of code, and some data."""
    header = bytearray(0x9C)
    code = (name.encode() + bytes(range(256)) * 2) * 16
    data = name.encode() * 9
    header[0x10:0x14] = b"EPOC"
    struct.pack_into("<I", header, 0x30, len(code))
    struct.pack_into("<I", header, 0x64, len(header))
    struct.pack_into("<I", header, 0x7C, len(code) + len(data))
    struct.pack_into("<I", header, 0x14, header_crc(header))
    return bytes(header) + code + data


def expected_files(work, icu_data):
    """Writes the built files and gives those of the two packages."""
    def built(relative):
        source = work / relative
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_bytes(program(source.stem) if source.suffix == ".exe" else f"{relative} fixture\n".encode())
        return source.read_bytes()

    browser = SYMBIAN / "browser"
    e32 = "build/browser/e32/"
    engine = {
        r"c:\sys\bin\brwebkit.exe": built(e32 + "brwebkit.exe"),
        r"c:\resource\brwebkit\fonts.conf": (browser / "engine/fonts.conf").read_bytes(),
    }
    icu = built("icu/install/share/icu/icudt70l.dat")
    if icu_data == "file":
        engine[r"c:\resource\brwebkit\icudt70l.dat"] = icu
    everything = {
        **engine,
        r"c:\sys\bin\browser.exe": built(e32 + "browser.exe"),
        r"c:\sys\bin\brwebkitsetup.exe": built(e32 + "brwebkitsetup.exe"),
        r"c:\sys\bin\BrowserWebKit.dll": (browser / "facade/prebuilt/BrowserEngine.dll").read_bytes(),
        r"c:\private\10003a3f\import\apps\browser_reg.rsc": built(e32 + "browser_reg.rsc"),
        r"c:\resource\apps\browser_aif.mif": built(e32 + "browser_aif.mif"),
        r"c:\data\webkit\test.html": (browser / "shell/test.html").read_bytes(),
        r"c:\data\webkit\home.html": (browser / "shell/home.html").read_bytes(),
    }
    for resource in ("browser_loc", "browser_ui"):
        everything[f"c:\\resource\\apps\\{resource}.rsc"] = built(f"{e32}{resource}.rsc")
        chinese = built(f"{e32}{resource}.r31")
        for language in (29, 30, 31):
            everything[f"c:\\resource\\apps\\{resource}.r{language}"] = chinese
    for page in sorted((SYMBIAN / "tests/benchmarks").glob("*.html")) + sorted((SYMBIAN / "tests/benchmarks").glob("*.js")):
        everything["c:\\data\\webkit\\bench\\" + page.name] = page.read_bytes()
    return everything, engine


def check_package(package, uid, name, expected, expander):
    image = package.read_bytes()
    assert struct.unpack_from("<III", image) == (0x10201A7A, 0, uid)
    kind, contents, _ = sis.field(image, 16)
    assert kind == 12
    sections = sis.fields(contents)
    kind, controller, _ = sis.field(sis.decompress(payload(sections, 3)))
    assert kind == 13
    children = sis.fields(controller)
    info = sis.fields(payload(children, 14)[:-2])
    assert struct.unpack("<I", payload(info, 9))[0] == uid
    names = next(raw for tag, value, raw in info if tag == 2)
    assert [text.decode("utf-16le") for text in sis.array(names, 1)] == [name]
    assert "yeatse".encode("utf-16le") in payload(children, 14)
    install = sis.fields(payload(children, 28))
    descriptions = sis.array(install[0][2], 24)
    units = sis.array(payload(sections, 30), 31)
    files = sis.array(units[0], 32)
    assert len(descriptions) == len(files) == len(expected)
    observed = {}
    for description, stored in zip(descriptions, files):
        kind, destination, _ = sis.field(description)
        assert kind == 1
        kind, compressed, _ = sis.field(stored)
        assert kind == 3
        observed[destination.decode("utf-16le")] = sis.decompress(compressed)
    for name in PROGRAMS:
        path = f"c:\\sys\\bin\\{name}.exe"
        if path not in expected:
            continue
        packaged, built = package.with_suffix(".packaged"), package.with_suffix(".built")
        packaged.write_bytes(observed[path])
        built.write_bytes(expected[path])
        assert packaged.stat().st_size < built.stat().st_size
        subprocess.run([str(expander), "--check", str(packaged), str(built)], check=True)
        observed[path] = expected[path]
    assert observed == expected, (observed.keys(), expected.keys())


def check(work, icu_data):
    everything, engine = expected_files(work, icu_data)
    environment = os.environ.copy()
    for name in ("E32_BUILD", "BROWSER_BUILD", "ICU_DIR", "FACADE_DLL", "SIS_CERTIFICATE", "SIS_KEY", "COMPRESS"):
        environment.pop(name, None)
    environment.update(SYMBIAN_WEBKIT_WORK=str(work), ICU_DATA=icu_data, SIS_VERSION="0.3.0")
    subprocess.run(["bash", str(SYMBIAN / "scripts/package-sis.sh")], env=environment, check=True)
    out = work / "sis"
    assert sorted(path.name for path in out.iterdir()) == ["BrowserEngine.zip", "e32-compress", "programs", "symbian-webkit-engine.sis", "symbian-webkit.sis"]
    check_package(out / "symbian-webkit.sis", 0xE1A5C012, "WebKit for Symbian", everything, out / "e32-compress")
    check_package(out / "symbian-webkit-engine.sis", 0xE1A5C013, "WebKit engine for Symbian", engine, out / "e32-compress")
    with zipfile.ZipFile(out / "BrowserEngine.zip") as archive:
        assert archive.namelist() == ["sys/bin/BrowserEngine.dll"]
        assert archive.read("sys/bin/BrowserEngine.dll") == everything[r"c:\sys\bin\BrowserWebKit.dll"]
    print(f"PASS: ICU_DATA={icu_data}; {len(everything)} and {len(engine)} payloads")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--icu-data", choices=("file", "static"), default="static")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="symbian-sis-package-") as temporary:
        check(Path(temporary), args.icu_data)


if __name__ == "__main__":
    main()
