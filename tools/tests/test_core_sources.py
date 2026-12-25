# SPDX-License-Identifier: GPL-3.0-only
"""The build compiles every source file under core/."""

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from recipe import osos

ROOT = Path(__file__).resolve().parents[2]
PLACED = (
    "resident/patches.c",
    "resident/panic/panic.S",
    "runtime/loader/package.c",
    "runtime/ui/native/native_lists.c",
    "runtime/overlays/info/info.c",
    "runtime/libraries/pcm/pcm.c",
)


class CoreSourcesTests(unittest.TestCase):
    def check(self, *names):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "core"
            for name in names:
                path = source / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            osos.check_sources(source)

    def test_the_core_has_no_file_the_build_skips(self):
        osos.check_sources(ROOT / "core")

    def test_files_in_the_known_folders_are_built(self):
        self.check(*PLACED)

    def test_a_file_outside_them_fails(self):
        for name in (
            "runtime/loose.c",
            "runtime/overlays/loose.c",
            "runtime/ui/veneer.S",
            "runtime/libraries/pcm/more/ring.c",
            "extra/new.c",
        ):
            with self.subTest(name=name):
                with self.assertRaisesRegex(ValueError, name):
                    self.check(*PLACED, name)

    def test_two_runtime_files_with_one_name_fail(self):
        for name in ("runtime/ui/package.c", "runtime/services/rv_libc.c"):
            with self.subTest(name=name):
                with self.assertRaisesRegex(ValueError, "same name"):
                    self.check(*PLACED, name)


if __name__ == "__main__":
    unittest.main()
