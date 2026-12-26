#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cachefile.py A B: where two files of compile.c differ (header, keys, or data of which object)."""
import pathlib, struct, sys


def parse(path):
    raw = pathlib.Path(path).read_bytes()
    size = struct.unpack_from("<I", raw)[0]
    count, at, objects = struct.unpack_from("<I", raw, size)[0], size + 4, []
    for _ in range(count):
        at = (at + 3) & ~3
        kind, key_size, data_size = struct.unpack_from("<iII", raw, at)
        key = raw[at + 12:at + 12 + key_size]
        start = (at + 12 + key_size + 7) & ~7
        assert start + data_size <= len(raw), path
        objects.append((kind, key, raw[start:start + data_size]))
        at = start + data_size
    return raw[:size], objects


def spans(a, b):
    where = [i for i in range(min(len(a), len(b))) if a[i] != b[i]]
    out = []
    for i in where:
        if out and i - out[-1][1] <= 4:
            out[-1][1] = i
        else:
            out.append([i, i])
    return out


if __name__ == "__main__":
    (ha, a), (hb, b) = parse(sys.argv[1]), parse(sys.argv[2])
    print(f"  header {'same' if ha == hb else 'DIFFERENT'}, objects {len(a)} and {len(b)}")
    a, b = (sorted(x, key=lambda o: (o[0], len(o[2]))) for x in (a, b))
    for (ka, keya, da), (kb, keyb, db) in zip(a, b):
        s = spans(da, db)
        print(f"  type {ka}/{kb} key {'same' if keya == keyb else 'different'} data {len(da)}/{len(db)} bytes, {len(s)} places differ")
        for lo, hi in s[:6]:
            print(f"    {lo}..{hi}: {da[lo:hi + 1][:24].hex()} | {db[lo:hi + 1][:24].hex()}")
