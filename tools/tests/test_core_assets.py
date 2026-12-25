# SPDX-License-Identifier: GPL-3.0-only

import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from recipe import core_assets, rvx_texts

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "rvx-sdk"))
import assets  # noqa: E402

SOURCE = ROOT / "core"


class CoreAssetsTests(unittest.TestCase):
    def test_sdk_lists_every_core_icon(self):
        listed = (ROOT / "rvx-sdk/assets.json").read_text().splitlines()
        self.assertEqual(
            [json.loads(line) for line in listed],
            assets.core_catalog(SOURCE / "runtime/assets"),
            "run rvx-sdk/assets.py --core core/runtime/assets > rvx-sdk/assets.json",
        )

    def test_trailer_holds_the_icons_the_text_pools_then_the_licence(self):
        pools = list(rvx_texts.catalog(SOURCE).entries())
        trailer = core_assets.build(SOURCE / "runtime/assets", pools)
        magic, count, size, reserved = core_assets.HEADER.unpack_from(trailer)
        self.assertEqual((magic, size, reserved), (core_assets.MAGIC, len(trailer), 0))
        pngs = sorted((SOURCE / "runtime/assets").glob("*.png"))
        self.assertEqual(count, len(pngs) + len(pools) + 1)
        tags = sorted(p.stem for p in (SOURCE / "runtime/translations").glob("*.toml"))
        self.assertEqual(
            [name for name, _ in pools],
            [f"translations/{tag}" for tag in ["en", *(t for t in tags if t != "en")]],
        )
        for index, (name, data) in enumerate(pools):
            entry = core_assets.rvx.ENTRY.unpack_from(
                trailer,
                core_assets.HEADER.size
                + (len(pngs) + index) * core_assets.rvx.ENTRY.size,
            )
            hashed, kind, codec, preload, _, offset, stored, size = entry
            self.assertEqual(hashed, core_assets.rvx.fnv1a(name.encode()))
            self.assertEqual(
                (kind, codec, preload),
                (core_assets.rvx.KIND_TRANSLATIONS, core_assets.rvx.RAW, 2),
            )
            self.assertEqual((offset % 4, stored, size), (0, len(data), len(data)))
            self.assertEqual(trailer[offset : offset + stored], data)
        entry = core_assets.rvx.ENTRY.unpack_from(
            trailer, core_assets.HEADER.size + (count - 1) * core_assets.rvx.ENTRY.size
        )
        hashed, kind, codec, preload, _, offset, stored, size = entry
        self.assertEqual(
            (hashed, kind, codec, preload),
            (
                core_assets.rvx.fnv1a(b"license"),
                core_assets.rvx.KIND_DATA,
                core_assets.rvx.LZ,
                2,
            ),
        )
        licence = core_assets.rvx.lz_decode(trailer[offset : offset + stored], size)
        self.assertTrue(
            licence.startswith(
                b"GNU GENERAL PUBLIC LICENSE\nVersion 3, 29 June 2007\n\nRepriseOS\n"
                b"Copyright (C) lgreitis and RepriseOS contributors\n"
            )
        )
        self.assertIn(
            b"The MIT License (MIT)\n\nCupertino Icons\n\n"
            b"Copyright (c) 2016 Vladimir Kharlampidi\n",
            licence,
        )

    def test_overlays_follow_the_text_pools_as_raw_modules(self):
        pools = list(rvx_texts.catalog(SOURCE).entries())
        module = b"RVOV" + bytes(range(9))
        trailer = core_assets.build(
            SOURCE / "runtime/assets", pools, [("info", module)]
        )
        count = core_assets.HEADER.unpack_from(trailer)[1]
        pngs = sorted((SOURCE / "runtime/assets").glob("*.png"))
        self.assertEqual(count, len(pngs) + len(pools) + 2)
        entry = core_assets.rvx.ENTRY.unpack_from(
            trailer,
            core_assets.HEADER.size
            + (len(pngs) + len(pools)) * core_assets.rvx.ENTRY.size,
        )
        hashed, kind, codec, preload, _, offset, stored, size = entry
        self.assertEqual(
            (hashed, kind, codec, preload),
            (core_assets.rvx.fnv1a(b"info"), core_assets.rvx.KIND_MODULE, 0, 2),
        )
        self.assertEqual((offset % 4, stored, size), (0, len(module), len(module)))
        self.assertEqual(trailer[offset : offset + stored], module)

    def test_takes_any_number_of_entries(self):
        pools = [(f"translations/x{i}", bytes([i] * 4)) for i in range(40)]
        module = b"RVOV" + bytes(range(9))
        trailer = core_assets.build(
            SOURCE / "runtime/assets", pools, [("info", module)]
        )
        count = core_assets.HEADER.unpack_from(trailer)[1]
        pngs = sorted((SOURCE / "runtime/assets").glob("*.png"))
        self.assertEqual(count, len(pngs) + len(pools) + 2)
        entries = [
            core_assets.rvx.ENTRY.unpack_from(
                trailer, core_assets.HEADER.size + i * core_assets.rvx.ENTRY.size
            )
            for i in range(count)
        ]
        hashed, *_, offset, stored, _ = entries[-2]
        self.assertEqual(hashed, core_assets.rvx.fnv1a(b"info"))
        self.assertEqual(trailer[offset : offset + stored], module)
        hashed, *_, offset, stored, size = entries[-1]
        self.assertEqual(hashed, core_assets.rvx.fnv1a(b"license"))
        licence = core_assets.rvx.lz_decode(trailer[offset : offset + stored], size)
        self.assertTrue(licence.startswith(b"GNU GENERAL PUBLIC LICENSE"))


if __name__ == "__main__":
    unittest.main()
