"""Describe default extensions without embedding packages in the firmware."""

import json
import re
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def resolve(directory, build_dir):
    defaults = json.loads((ROOT / "firmware/core-extensions.json").read_text())
    if (
        not isinstance(defaults, list)
        or not defaults
        or len(set(defaults)) != len(defaults)
        or not all(re.fullmatch(r"[a-z][a-z0-9_-]{0,31}", name) for name in defaults)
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
        "defaults": defaults,
    }
    path = directory / "policy.json"
    path.write_text(json.dumps(policy) + "\n")
    return {
        "format": "reprise-extension-defaults-v1",
        "files": {"policy": str(path.resolve())},
    }
