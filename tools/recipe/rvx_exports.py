# SPDX-License-Identifier: GPL-3.0-only
"""The export tables of the libraries the RVX runtime answers itself, from
rvx-sdk/core.toml and rvx-sdk/reprise.toml: the library's id hash as
<ID>_LIBRARY_HASH, then one <ID>_EXPORT(hash, name) line per export, sorted by
FNV-1a hash, for core/runtime/loader/package.c to include. The runtime holds no name
strings; it finds an import by its hash. An export a core library defines
(core/runtime/loader/library.c) is a <ID>_LIBRARY_EXPORT(hash, index) line."""

import sys
from pathlib import Path

import tomllib

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "rvx-sdk"))
import manifest

SDK = Path(__file__).resolve().parents[2] / "rvx-sdk"
LIBRARIES = ("core", "reprise")


def names(library, sdk=SDK):
    """The export names of `library`."""
    document = tomllib.loads((Path(sdk) / f"{library}.toml").read_text())
    return manifest.exports(document)


def include(library, sdk=SDK, moved=None):
    """`moved` maps an export a core library defines to that library's index."""
    document = tomllib.loads((Path(sdk) / f"{library}.toml").read_text())
    table = sorted((manifest.fnv1a(name), name) for name in manifest.exports(document))
    prefix = document["id"].upper()
    hashed = manifest.fnv1a(document["id"])
    moved = moved or {}
    return f"#define {prefix}_LIBRARY_HASH {hashed:#010x}u\n" + "".join(
        f"{prefix}_LIBRARY_EXPORT({h:#010x}, {moved[name]})\n"
        if name in moved
        else f"{prefix}_EXPORT({h:#010x}, {name})\n"
        for h, name in table
    )


def write(directory, sdk=SDK, moved=None):
    """Writes rvx_<library>_exports.inc for each library, leaving an unchanged
    file alone."""
    for library in LIBRARIES:
        text = include(library, sdk, moved if library == "core" else None)
        out = Path(directory) / f"rvx_{library}_exports.inc"
        if not out.exists() or out.read_text() != text:
            out.write_text(text)
