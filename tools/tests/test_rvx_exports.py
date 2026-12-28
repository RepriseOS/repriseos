# SPDX-License-Identifier: GPL-3.0-only
"""The runtime's export tables."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from recipe import rvx_exports


class ExportTests(unittest.TestCase):
    def test_an_export_of_a_core_library_names_its_library(self):
        hashed = rvx_exports.manifest.fnv1a("rv_accessory_open")
        text = rvx_exports.include("core", moved={"rv_accessory_open": 2})
        self.assertIn(f"CORE_LIBRARY_EXPORT({hashed:#010x}, 2)\n", text)
        self.assertNotIn("rv_accessory_open", text)
        self.assertIn(", rv_alloc)\n", text)

    def test_the_table_is_sorted_by_hash(self):
        lines = rvx_exports.include("core", moved={"rv_pcm_open": 0}).splitlines()[1:]
        hashes = [int(line.split("(")[1].split(",")[0], 16) for line in lines]
        self.assertEqual(hashes, sorted(hashes))
        self.assertEqual(len(hashes), len(rvx_exports.names("core")))


if __name__ == "__main__":
    unittest.main()
