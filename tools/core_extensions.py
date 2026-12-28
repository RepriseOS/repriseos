"""Describe default extensions without embedding packages in the firmware."""

import json
import re
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def resolve(directory, build_dir):
    # Each default with its generation. The installer offers an iPod every generation
    # once. A new default takes the next number, starting with a release.
    defaults = json.loads((ROOT / "firmware/core-extensions.json").read_text())
    if (
        not isinstance(defaults, dict)
        or not defaults
        or not all(re.fullmatch(r"[a-z][a-z0-9_-]{0,31}", name) for name in defaults)
        or not all(type(g) is int and 1 <= g <= 999 for g in defaults.values())
    ):
        raise ValueError("Invalid default extension IDs")

    data = (build_dir / "osos.data").read_bytes()
    marker = b"RepriseRVX1\0"
    api, firmware = struct.unpack_from("<II", data, data.index(marker) + len(marker))
    header = (ROOT / "core/runtime/internal.h").read_text()
    layout = re.search(r"RVX_API_LAYOUT = \(RVX_API_MAJOR << 16\) \| (\d+)", header)
    if not layout or int(layout[1]) > (api & 0xFFFF):
        raise ValueError("Missing or incompatible RVX layout")
    policy = {
        "api": api,
        "minimum_sdk": (api & 0xFFFF0000) | int(layout[1]),
        "firmware_id": firmware,
        "defaults": list(defaults),
        "added": {name: g for name, g in defaults.items() if g > 1},
    }
    path = directory / "policy.json"
    path.write_text(json.dumps(policy) + "\n")
    return {
        "format": "reprise-extension-defaults-v1",
        "files": {"policy": str(path.resolve())},
    }
