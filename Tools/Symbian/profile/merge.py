#!/usr/bin/env python3
"""Make browser.profdata.xz and browser.order.xz from the counters of runs.

  profile/merge.py --profdata /path/to/llvm-profdata *.profraw
"""
import argparse
import lzma
import subprocess
import tempfile
from pathlib import Path


def hot_functions(text):
    """Names in the order of their highest counter, of those that ran."""
    counts = {}
    lines = text.split("\n")
    index = 0
    while index < len(lines):
        if lines[index] != "# Func Hash:":
            index += 1
            continue
        # A function that only its file sees is <file>;<name>.
        name = lines[index - 1].split(";")[-1]
        number = int(lines[index + 3])
        counters = map(int, lines[index + 5:index + 5 + number])
        counts[name] = max(counts.get(name, 0), max(counters, default=0))
        index += 5 + number
    return sorted((name for name in counts if counts[name]), key=lambda name: (-counts[name], name))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("runs", nargs="+")
    parser.add_argument("--profdata", default="llvm-profdata")
    parser.add_argument("--output", type=Path, default=Path(__file__).parent)
    args = parser.parse_args()

    def merge(*options):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "merged"
            subprocess.run([args.profdata, "merge", *options, "-o", output, *args.runs], check=True)
            return output.read_bytes()

    order = "".join(name + "\n" for name in hot_functions(merge("--text").decode()))
    for name, data in ("browser.profdata", merge()), ("browser.order", order.encode()):
        path = args.output / (name + ".xz")
        path.write_bytes(lzma.compress(data, preset=9 | lzma.PRESET_EXTREME))
        print(f"{path}: {path.stat().st_size} bytes of {len(data)}")


if __name__ == "__main__":
    main()
