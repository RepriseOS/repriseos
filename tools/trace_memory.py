#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Print the memory trace of a build made with tools/build.py --trace.

tools/trace_memory.py RAM.bin --packages FOLDER     the records and what is still held

RAM.bin is an image of the iPod's memory, such as the emulator's pmemsave writes.
FOLDER holds the *.rvx files, whose names stand for the owners. Bytes are those the
heap charges with its block header. The trace covers RepriseOS and its extensions.
Apple's own blocks show only in the free heap of each record."""

import argparse
import struct
import sys
from collections import Counter
from pathlib import Path

MAGIC = b"RVX COST TRACE 1"
HEADER = struct.Struct("<16s6I")
RECORD = struct.Struct("<IBBH4I")
KINDS = (
    None,
    "alloc",
    "free",
    "library",
    "library gone",
    "module",
    "module gone",
    "use",
    "screen",
    "screen gone",
    "work",
    "boot part gone",
)
ALLOC, FREE = 1, 2


def fnv1a(text):
    value = 2166136261
    for byte in text.encode():
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return value


def read(ram):
    """(header, records in order, records lost) of the trace in `ram`."""
    at = -1
    while (at := ram.find(MAGIC, at + 1)) >= 0:
        if at + HEADER.size > len(ram):
            break
        _, version, count, size, written, least, least_at = HEADER.unpack_from(ram, at)
        # The name also stands in the file the iPod loaded the runtime from.
        if version == 1 and size == RECORD.size and count and written:
            break
    else:
        raise ValueError("no memory trace: is this a build with --trace?")
    if at < 0 or at + HEADER.size + count * size > len(ram):
        raise ValueError("the memory trace is cut off")
    first = max(0, written - count)
    records = [
        RECORD.unpack_from(ram, at + HEADER.size + (i % count) * size)
        for i in range(first, written)
    ]
    return {"written": written, "least": least, "least_at": least_at}, records, first


def held(records):
    """What each owner took and did not give back within the records."""
    live = Counter()
    for _, kind, _, _, owner, _, size, _ in records:
        if kind in (ALLOC, FREE):
            live[owner] += size if kind == ALLOC else -size
    return live


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("ram", type=Path)
    parser.add_argument("--packages", type=Path, metavar="FOLDER")
    parser.add_argument("--libraries", nargs="*", default=[], metavar="NAME")
    parser.add_argument("--blocks", action="store_true", help="list each block too")
    args = parser.parse_args()
    try:
        header, records, lost = read(args.ram.read_bytes())
    except (OSError, ValueError) as error:
        parser.error(str(error))
    files = args.packages.rglob("*.rvx") if args.packages else ()
    names = {fnv1a(path.stem): path.stem for path in files} | {0: "core"}
    modules = {fnv1a(name): name for name in args.libraries}
    for us, kind, ui, _, owner, what, size, free in records:
        if kind in (ALLOC, FREE) and not args.blocks:
            continue
        subject = modules.get(what, f"{what:#x}")
        print(
            f"{us / 1000:>12.1f} ms {'ui' if ui else '--'} {KINDS[kind]:<15}"
            f"{names.get(owner, f'{owner:#x}'):<26}{subject:<12}{size:>8} {free:>10} free"
        )
    print(f"{header['written']} records, {lost} lost")
    print(f"least free {header['least']:,} at {header['least_at'] / 1000:.1f} ms")
    for owner, size in held(records).most_common():
        if size:
            print(f"  {names.get(owner, f'{owner:#x}'):<26}{size:>+10,}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
