# SPDX-License-Identifier: GPL-3.0-only
"""The rows of Apple's menus and the indicators an interface reads."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PAGES = ROOT / "core/runtime/libraries/pages"
MODEL = Path(__file__).resolve().parent / "menurows"
FLAGS = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-g", "-O1"]
FLAGS += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]


class MenuRowTests(unittest.TestCase):
    def test_rows_and_indicators(self):
        """Order, hidden and hosted rows, redraws, selecting and indicators."""
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            (work / "page.h").write_text((MODEL / "page.h").read_text())
            (work / "apple.h").write_text('#include "page.h"\n')
            (work / "runtime/hooks").mkdir(parents=True)
            (work / "runtime/hooks/core_sites.h").write_text("")
            # A 64-bit host cannot cast an address to 32 bits in an initializer.
            source = (PAGES / "rows.c").read_text()
            self.assertIn("(u32)set_visible", source)
            (work / "rows.c").write_text(
                source.replace("(u32)set_visible", "(uintptr_t)set_visible")
            )
            command = ["cc", *FLAGS, f"-I{work}", f"-I{ROOT / 'rvx-sdk'}"]
            command += [work / "rows.c", MODEL / "test_rows.c", "-o", work / "rows"]
            subprocess.run(command, check=True)
            subprocess.run([work / "rows"], check=True, timeout=60)

    def test_copies_keep_their_row(self):
        """A row of Music, Extras or Videos opens the Main menu's row of its name."""
        source = (PAGES / "stock.c").read_text()
        table = re.search(r"copies\[\]\[2\] = \{(.*?)\n\};", source, re.S)[1]
        pairs = re.findall(
            r"\{RES_(\w+)Menu_(\w+)_Item, RES_MainMenu_(\w+)_Item\}", table
        )
        self.assertEqual(len(pairs), table.count("{"))
        for menu, row, copy in pairs:
            with self.subTest(menu=menu, row=row):
                self.assertEqual(row, copy)
        header = (ROOT / "rvx-sdk/osos-2.0.5.h").read_text()
        # Videos > Settings has a screen of its own. Apple hides Extras > Debug.
        alone = {"Videos": {"Settings"}, "Extras": {"Debug"}}
        for menu in ("Music", "Extras", "Videos"):
            rows = set(re.findall(rf"#define RES_{menu}Menu_(\w+)_Item ", header))
            named = {row for of, row, _ in pairs if of == menu}
            self.assertEqual(rows - named, alone.get(menu, set()))


if __name__ == "__main__":
    unittest.main()
