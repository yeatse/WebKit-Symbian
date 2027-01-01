#!/usr/bin/env python3
"""Write a Clang VFS overlay that finds the files of the given directories in any case.

The sources and headers of Symbian's own programs name each other in all kinds
of cases, as the SDK's tools run on Windows.
"""
import json
from pathlib import Path
import sys

output, *directories = sys.argv[1:]
roots = []
for directory in map(Path, directories):
    files = sorted(path for path in directory.iterdir() if path.is_file())
    roots.append({"name": str(directory), "type": "directory", "contents": [
        {"name": path.name, "type": "file", "external-contents": str(path)} for path in files]})
text = json.dumps({"version": 0, "case-sensitive": "false", "roots": roots})
if not Path(output).exists() or Path(output).read_text() != text:
    Path(output).write_text(text)
