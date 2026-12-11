"""Resolve the former built-in features for the firmware bundle."""

import hashlib
import json
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PINS = ROOT / "firmware/core-extensions.json"
SDK = ROOT / "rvx-sdk"
sys.path.insert(0, str(SDK))
import manifest  # noqa: E402
import rvx  # noqa: E402


def target():
    settings = dict(
        line.split(" := ", 1)
        for line in (SDK / "rv_firmware.mk").read_text().splitlines()
        if " := " in line
    )
    return manifest.api_word(settings["RV_API"]), int(settings["RV_FIRMWARE_ID"], 0)


def version(word):
    return f"{word >> 16}.{word & 0xFFFF}"


def validate(data, api, firmware):
    """Match the firmware and API checks in payload/rvx/package.c."""
    header, _ = rvx.unpack(data)
    if header["firmware"] != firmware:
        raise ValueError(
            f"expected firmware {firmware:#x}, got {header['firmware']:#x}"
        )
    sdk = header["api"]
    if sdk >> 16 != api >> 16 or sdk < manifest.OLDEST_API:
        raise ValueError(
            f"incompatible SDK {version(sdk)}, need layout {version(manifest.OLDEST_API)}"
        )
    body = data[rvx.HEADER.size :]
    if rvx.fnv1a(body) != header["body_hash"]:
        raise ValueError("invalid RVX body hash")
    minimum = manifest.HEADER.unpack_from(body)[2]
    if minimum >> 16 != api >> 16 or minimum > api:
        raise ValueError(
            f"requires API {version(minimum)}, firmware provides {version(api)}"
        )


def resolve(directory, local=None):
    api, firmware = target()
    files = {}
    for package_id, pin in json.loads(PINS.read_text()).items():
        filename = f"{package_id}.rvx"
        if local is None:
            tag = f"{package_id}/v{pin['version']}"
            url = f"https://github.com/RepriseOS/extensions/releases/download/{tag}/{filename}"
            path = directory / filename
            with urllib.request.urlopen(url, timeout=60) as response:
                data = response.read(16 * 1024 * 1024 + 1)
        else:
            path = local / filename
            data = path.read_bytes()
        if hashlib.sha256(data).hexdigest() != pin["sha256"]:
            raise ValueError(
                f"{filename} differs from the pinned {pin['version']} package"
            )
        try:
            validate(data, api, firmware)
        except ValueError as error:
            raise ValueError(f"{filename}: {error}") from error
        if local is None:
            path.write_bytes(data)
        files[package_id.replace("-", "_")] = str(path.resolve())
    return {"format": "reprise-core-extensions-v1", "files": files}
