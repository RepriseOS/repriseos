# SPDX-License-Identifier: GPL-3.0-only
"""The runtime's own bitmaps, payload/rvx/assets/<name>.png as Settings pane
icons (menu masks), lz-compressed behind a header and an rvx entry table after
the runtime in reprise.bin, then its text pools raw, then its core overlays
and core libraries raw as modules, then the Licence page of payload/rvx/credits.toml
lz-compressed as data entry `license`. Entry offsets are relative to the
trailer; the runtime reads an icon while it is shown, a pool at boot and on a
language switch, an overlay while one of its screens is open, a library while
an extension that imports from it loads, and the Licence page while
Settings > RepriseOS Info shows it."""

import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "rvx-sdk"))
import bitmap
import credits
import rvx

MAGIC = 0x41435652  # RVCA
HEADER = struct.Struct("<4I")  # magic, count, bytes, reserved
MAX_COUNT = 16  # RVX_CORE_ASSETS_MAX in payload/rvx/internal.h
# The runtime's licence. credits.toml beside the assets folder gives the
# Licence page Settings > RepriseOS Info shows for RepriseOS.
LICENSE = "GPL-3.0-only"
CREDITS = "credits.toml"
NAME = "RepriseOS"


def license_page(folder):
    """The Licence page of credits.toml in the parent of `folder`."""
    loaded = credits.load(folder.parent / CREDITS, name=NAME, fixed_license=LICENSE)
    return credits.license_page(loaded, name=NAME)[0]


def build(folder, pools=(), overlays=()):
    """The trailer of the bitmaps in `folder`, the (name, data) text pools, the
    (name, module) core overlays and libraries (rvx_runtime.py) and the
    Licence page."""
    pngs = sorted(folder.glob("*.png"))
    pools = list(pools)
    overlays = list(overlays)
    licence = license_page(folder)
    entries = bytearray()
    payloads = bytearray()
    base = HEADER.size + rvx.ENTRY.size * (len(pngs) + len(pools) + len(overlays) + 1)
    for png in pngs:
        mask = bitmap.png_to_bmap(png.read_bytes(), "icon")
        stream = rvx.lz_encode(mask)
        entries += rvx.ENTRY.pack(
            rvx.fnv1a(png.stem.encode()),
            rvx.KIND_BITMAP,
            rvx.LZ,
            rvx.PRELOAD.index("optional"),
            0,
            base + len(payloads),
            len(stream),
            len(mask),
        )
        payloads += rvx.padded(stream)
    for name, data in pools:
        entries += rvx.ENTRY.pack(
            rvx.fnv1a(name.encode()),
            rvx.KIND_TRANSLATIONS,
            rvx.RAW,
            rvx.PRELOAD.index("never"),
            0,
            base + len(payloads),
            len(data),
            len(data),
        )
        payloads += rvx.padded(data)
    for name, module in overlays:
        entries += rvx.ENTRY.pack(
            rvx.fnv1a(name.encode()),
            rvx.KIND_MODULE,
            rvx.RAW,
            rvx.PRELOAD.index("never"),
            0,
            base + len(payloads),
            len(module),
            len(module),
        )
        payloads += rvx.padded(module)
    stream = rvx.lz_encode(licence)
    entries += rvx.ENTRY.pack(
        rvx.fnv1a(b"license"),
        rvx.KIND_DATA,
        rvx.LZ,
        rvx.PRELOAD.index("never"),
        0,
        base + len(payloads),
        len(stream),
        len(licence),
    )
    payloads += rvx.padded(stream)
    count = len(pngs) + len(pools) + len(overlays) + 1
    if count > MAX_COUNT:
        raise ValueError(f"The runtime reads at most {MAX_COUNT} assets, not {count}")
    total = base + len(payloads)
    return HEADER.pack(MAGIC, count, total, 0) + entries + payloads
