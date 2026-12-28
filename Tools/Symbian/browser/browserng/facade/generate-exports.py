#!/usr/bin/env python3
"""Writes ForwardedExports.inc, the exports of the ROM's BrowserEngine.dll that
the facade only forwards, and browserengine.def, which fixes the ordinals."""

from pathlib import Path

# Those with an implementation in Exports.cpp.
IMPLEMENTED = {1, 54, 55, 58, 59, 60, 61, 62, 68, 69, 70, 71, 72, 73, 74, 75, 77, 78}
COUNT = 86
# Exports.cpp's additions for the standalone package's browser.
OWN = 2

directory = Path(__file__).parent
ordinals = range(1, COUNT + 1)
(directory / "ForwardedExports.inc").write_text(
    "".join(f"FORWARD({n:02}, {n})\n" for n in ordinals if n not in IMPLEMENTED))
(directory / "browserengine.def").write_text(
    "EXPORTS\n" + "".join(f"\tord{n:02} @ {n} NONAME\n" for n in range(1, COUNT + OWN + 1)))
