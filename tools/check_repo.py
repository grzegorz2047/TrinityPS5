#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""What must never be in this repository: binaries, private paths, addresses. Looks at the files git tracks."""
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LARGEST = 200_000
RULES = [
    ("a private IP address", re.compile(r"\b(?:192\.168|10\.\d{1,3}|172\.(?:1[6-9]|2\d|3[01]))\.\d{1,3}\.\d{1,3}\b")),
    ("a home folder", re.compile(r"[A-Za-z]:[\\/]Users[\\/](?!<)\w+|/home/(?!runner)\w+/")),
    ("a drive path", re.compile(r"\b[D-Z]:\\\w+")),
    ("an e-mail address", re.compile(r"\b[\w.+-]+@[\w-]+\.[a-z]{2,}\b")),
    ("a token", re.compile(r"\b(?:gh[pousr]_|github_pat_|sk-)[A-Za-z0-9_-]{20,}")),
]
ALLOWED = re.compile(r"noreply@")


def problems_in(name, data):
    if b"\0" in data:
        yield f"{name}: binary file"
        return
    if len(data) > LARGEST:
        yield f"{name}: {len(data)} bytes, more than {LARGEST}"
    for number, line in enumerate(data.decode("utf-8", "replace").splitlines(), 1):
        for what, rule in RULES:
            if any(not ALLOWED.search(m[0]) for m in rule.finditer(line)):
                yield f"{name}:{number}: {what}"


def main():
    names = subprocess.run(["git", "ls-files", "-z"], cwd=ROOT, capture_output=True, check=True).stdout.decode().split("\0")
    found = [p for n in names if n for p in problems_in(n, (ROOT / n).read_bytes())]
    print("\n".join(found) or f"{len(names) - 1} files, nothing found")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
