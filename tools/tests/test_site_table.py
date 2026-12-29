# SPDX-License-Identifier: GPL-3.0-only
"""The named hook sites agree with rv_sites.h and the firmware header."""

import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from recipe import rvx_sites  # noqa: E402

TABLE = ROOT / "core/runtime/hooks/site_table.inc"
SITES = ROOT / "rvx-sdk/rv_sites.h"
HOOK = re.compile(r"\bRV_(?:CORE_)?SITE_\w+")
CHAIN = re.compile(r"\{(RV_(?:CORE_)?SITE_\w+),[^,]+,[^,]+,\s*\w+,\s*([01]),")
ROW = re.compile(r"\{RV_SITE_(\w+),\s*([^,]+),")
PROGRAM = """
#include <stdint.h>
#include <stdio.h>
#include "osos-2.0.5.h"
#include "rv_sites.h"
enum { CALL, VTABLE, ENTRY, ENTRY_NORETURN, WORD, INSERT, BRANCH, OBSERVE, JUMP };
static const struct { uint32_t id, address, word, kind, chain, argc, copy; } named[] = {
#include "site_table.inc"
};
int main(void)
{
    for (unsigned i = 0; i < sizeof named / sizeof named[0]; i++)
        printf("%u %u\\n", named[i].id, named[i].address);
    return 0;
}
"""


def fnv1a(name):
    value = 0x811C9DC5
    for byte in name.encode():
        value = ((value ^ byte) * 0x01000193) & 0xFFFFFFFF
    return value


class SiteTableTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.names = ROW.findall(TABLE.read_text())
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "table.c"
            source.write_text(PROGRAM)
            binary = Path(directory) / "table"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Werror", "-I", str(TABLE.parent)]
                + ["-I", str(SITES.parent), str(source), "-o", str(binary)],
                check=True,
            )
            output = subprocess.check_output([str(binary)], text=True)
        cls.rows = [tuple(map(int, line.split())) for line in output.splitlines()]

    def test_shared_sites_take_several_hooks(self):
        """A site that two files of the core hook has `chain` set. A site without
        it refuses the second hook."""
        users = {}
        for source in (ROOT / "core/runtime").rglob("*.c"):
            for name in set(HOOK.findall(source.read_text())):
                users.setdefault(name, []).append(source.name)
        tables = TABLE.read_text() + TABLE.with_name("site_table_core.inc").read_text()
        chains = dict(CHAIN.findall(tables))
        shared = {name: files for name, files in users.items() if len(files) > 1}
        self.assertIn("RV_CORE_SITE_Model_Notify_entry", shared)
        self.assertIn("RV_SITE_MediaList_OnTheGoAdd_call", shared)
        for name, files in shared.items():
            self.assertEqual(chains[name], "1", (name, files))

    def test_every_row_names_its_site(self):
        self.assertEqual(len(self.names), len(self.rows))
        for (name, address), (_, value) in zip(self.names, self.rows):
            with self.subTest(name=name):
                self.assertRegex(address, r"^(SITE|ADDR)_\w+( \+ \w+)?$")
                self.assertGreaterEqual(value, 0x08000000)

    def test_ids_are_the_fnv1a_hash_of_the_name(self):
        for (name, _), (site_id, _) in zip(self.names, self.rows):
            with self.subTest(name=name):
                self.assertEqual(site_id, fnv1a(name))

    def test_ids_and_addresses_are_unique(self):
        ids = [row[0] for row in self.rows]
        addresses = [row[1] for row in self.rows]
        self.assertEqual(len(ids), len(set(ids)))
        self.assertEqual(len(addresses), len(set(addresses)))

    def test_one_row_is_observed(self):
        """hooks.c keeps one chain for the OBSERVE kind."""
        self.assertEqual(len(re.findall(r"\bOBSERVE\b", TABLE.read_text())), 1)

    def test_rv_sites_lists_exactly_the_table(self):
        public = re.findall(r"#define RV_SITE_(\w+) ", SITES.read_text())
        self.assertEqual(sorted(public), sorted(name for name, _ in self.names))

    def test_the_generated_rows_give_every_field_back(self):
        hooks = TABLE.parent
        header, lines = rvx_sites.tables(hooks)
        callings = re.findall(r"\{(\d+), (0x[0-9a-f]+)\}", header)
        packed = [
            [field.strip() for field in line[5:-1].split(",")]
            for line in lines.splitlines()
        ]
        rows = rvx_sites.rows(TABLE) + rvx_sites.rows(hooks / "site_table_core.inc")
        self.assertEqual(len(packed), len(rows))
        for (*fields, calling), (*expected, argc, copy) in zip(packed, rows):
            self.assertEqual(fields, expected)
            pair = [int(value, 0) for value in callings[int(calling)]]
            self.assertEqual(pair, [int(argc, 0), int(copy, 0)])


if __name__ == "__main__":
    unittest.main()
