# SPDX-License-Identifier: GPL-3.0-only
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import core_extensions as core
from core_extensions import manifest, rvx

API = manifest.api_word("2.19")
FIRMWARE = 0x660EB6FF


def package(sdk="2.19", minimum="2.12", firmware=FIRMWARE):
    document = dict(
        id="probe",
        name="Probe",
        description="Test",
        version="1",
        author="a",
        license="GPL-3.0-only",
        repository="https://github.com/RepriseOS/repriseos",
        category="other",
        api=minimum,
        module=[dict(name="main", trigger="always")],
    )
    module = rvx.MODULE.pack(4, 0, 0, 0, 0, 0, 0) + bytes(4)
    data, _ = rvx.pack_extension(
        manifest.compile_manifest(document),
        [("main", module)],
        [],
        manifest.api_word(sdk),
        firmware,
    )
    return data


class CoreExtensionTests(unittest.TestCase):
    def test_correct_hash_does_not_make_an_old_layout_compatible(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            data = package("2.6", "2.6")
            (root / "probe.rvx").write_bytes(data)
            pins = root / "pins.json"
            pins.write_text(
                json.dumps(
                    {
                        "probe": {
                            "version": "1",
                            "sha256": hashlib.sha256(data).hexdigest(),
                        }
                    }
                )
            )
            with patch.object(core, "PINS", pins):
                with self.assertRaisesRegex(
                    ValueError, "probe.rvx: incompatible SDK 2.6"
                ):
                    core.resolve(root, root)

    def test_sdk_layout_and_minimum_are_separate(self):
        for sdk in ("2.12", "2.19", "2.20"):
            core.validate(package(sdk), API, FIRMWARE)
        core.validate(package(minimum="2.19"), API, FIRMWARE)
        with self.assertRaisesRegex(ValueError, "requires API 2.19"):
            core.validate(package(minimum="2.19"), API - 1, FIRMWARE)

    def test_incompatible_or_damaged_packages(self):
        data = package()
        for bad in (
            data[:10],
            bytes(4) + data[4:],
            data[:4] + bytes(4) + data[8:],
            data[: rvx.HEADER.size] + bytes(8) + data[rvx.HEADER.size + 8 :],
            data[:-1] + b"x",
            package(firmware=1),
            package("3.0"),
            package(minimum="3.0"),
            package(minimum="2.20"),
        ):
            with self.subTest(header=bad[:40]), self.assertRaises(ValueError):
                core.validate(bad, API, FIRMWARE)
