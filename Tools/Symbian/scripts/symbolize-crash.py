#!/usr/bin/env python3
"""Names the functions of the engine in a crash.txt.

    symbolize-crash.py crash.txt brwebkit.elf

brwebkit.elf is that of the same build (the CI "elf" artifact): its build id
has to be the one of a report. An address of a system library stays as it is,
with the words of code there, to look for in the phone's firmware.
"""

import argparse
import re
import shutil
import subprocess
import sys


def tool(name):
    return shutil.which(name) or sys.exit("needs " + name)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("report")
    parser.add_argument("elf")
    arguments = parser.parse_args()
    elf = arguments.elf
    with open(arguments.report, errors="replace") as file:
        text = file.read()

    headers = subprocess.run([tool("llvm-readelf"), "-nlW", elf], check=True, capture_output=True, text=True).stdout
    build = re.search(r"Build ID: (\w+)", headers).group(1)
    base = int(re.search(r"LOAD\s+\S+\s+(0x\w+)", headers).group(1), 16)

    offsets = sorted({int(offset, 16) for offset in re.findall(r" \+([0-9a-f]+)", text)})
    # The call of a return address is before it.
    queries = "".join(f"{hex(base + offset & ~1)}\n{hex(base + (offset & ~1) - 2)}\n" for offset in offsets)
    output = subprocess.run([tool("llvm-symbolizer"), "--obj=" + elf, "--inlining=false", "--relativenames", "--output-style=GNU", "-C"],
                            input=queries, check=True, capture_output=True, text=True).stdout.split("\n")
    names = {}
    for i, offset in enumerate(offsets):
        names[offset] = [output[4 * i + j] + "  " + output[4 * i + j + 1] for j in (0, 2)]

    for line in text.splitlines():
        if line.startswith("fault "):
            print("\n" + line)
            identifier = re.search(r"build (\w+)", line).group(1)
            if identifier not in build:
                print(f"  not of this program, whose build is {build}: the names below are wrong")
        elif line.startswith(("exception ", "r0=")):
            print(line)
        else:
            exact = line.startswith("pc ")
            line = re.sub(r"^stack \d+ of \d+:", "", line)
            for word in re.findall(r" (\+?[0-9a-f]+(?:=[0-9a-f,]+)?)(?= |$)", line) or [line]:
                name = names[int(word[1:], 16)][0 if exact else 1] if word.startswith("+") else ""
                print(f"  {line[:3].strip() if line[:3] in ('pc ', 'lr ') else '':3}{word}  {name}")


main()
