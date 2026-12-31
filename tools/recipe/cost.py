# SPDX-License-Identifier: GPL-3.0-only
"""What a build takes in memory, as numbers: the fixed reservation, the runtime
that stays on the heap, the part the boot frees, and each core overlay and core
library. tools/build.py writes it to .build/payload/cost.json and tools/cost.py
adds the packages to it."""

import json
import re
import struct
from pathlib import Path

import tomllib

from .rvx_exports import SDK, manifest
from .symbols import read, require

FORMAT = 1
# The header link_overlay (rvx_runtime.py) puts before a module: magic, the
# runtime's hash, stored bytes, bytes in memory, both relocation counts.
MODULE = struct.Struct("<6I")
EXPORT_BYTES = 8
# What a module's manifest lists that loads a library without an import
# (core/runtime/loader/library.c).
DECLARED = {"events": "events"}


def runtime(symbols):
    """The parts of the runtime's image, in the order they lie in memory."""
    at = {
        name: require(symbols, name)
        for name in (
            "rvx_exports",
            "__rvx_data_start",
            "__rvx_data_end",
            "__rvx_boot_start",
            "__runtime_end",
        )
    }
    base = at["rvx_exports"]
    return {
        "code": at["__rvx_data_start"] - base,
        "data": at["__rvx_data_end"] - at["__rvx_data_start"],
        "bss": at["__rvx_boot_start"] - at["__rvx_data_end"],
        "retained": at["__rvx_boot_start"] - base,
        "boot": at["__runtime_end"] - at["__rvx_boot_start"],
    }


def module(kind, data):
    _, _, stored, memory, own, outside = MODULE.unpack_from(data)
    return {
        "kind": kind,
        "memory": memory,
        "stored": stored,
        "bss": memory - stored,
        "relocations": own + outside,
        "read": len(data),
    }


def providers(listing):
    """The core library of each moved export, from rvx_core_exports.inc and
    rvx_libraries.inc."""
    names = {
        int(index): name.lower()
        for name, index in re.findall(
            r"#define RVX_LIBRARY_(\w+) (\d+)\n",
            (listing / "rvx_libraries.inc").read_text(),
        )
    }
    moved = {
        int(symbol, 16): names[int(index)]
        for symbol, index in re.findall(
            r"CORE_LIBRARY_EXPORT\((0x[0-9a-f]+), (\d+)\)",
            (listing / "rvx_core_exports.inc").read_text(),
        )
    }
    document = tomllib.loads((SDK / "core.toml").read_text())
    return {
        name: moved[manifest.fnv1a(name)]
        for name in sorted(manifest.exports(document))
        if manifest.fnv1a(name) in moved
    }


def report(directory, used, reserved, trailer, modules, libraries, prefix):
    """`trailer` is the runtime's image with its relocations, `modules` the
    (name, bytes) pairs of the asset trailer, `libraries` the names that are core
    libraries."""
    directory = Path(directory)
    symbols = read(directory / "rvx/link-0.elf", prefix)
    parts = runtime(symbols)
    exported = providers(directory)
    count = len(manifest.exports(tomllib.loads((SDK / "core.toml").read_text())))
    return {
        "format": FORMAT,
        "fixed": {"used": used, "reserved": reserved},
        "runtime": {
            **parts,
            "exports": count * EXPORT_BYTES,
            "read": len(trailer),
        },
        "modules": {
            name: module("library" if name in libraries else "overlay", data)
            for name, data in sorted(modules)
        },
        "providers": exported,
        "declared": DECLARED,
    }


def write(path, values):
    Path(path).write_text(json.dumps(values, indent=1, sort_keys=True) + "\n")
