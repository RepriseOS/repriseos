# SPDX-License-Identifier: GPL-3.0-only
"""The scaler, the cache and the thumbnails behind rv_cover_get, and the photos."""

import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CORE = ROOT / "core"
LIBRARY = CORE / "runtime/libraries/covers"
TESTS = Path(__file__).resolve().parent / "covers"


class CoverTests(unittest.TestCase):
    def run_with(self, *arguments):
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / "covers"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-g", "-O1"]
                + ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
                + [*arguments, "-o", binary, "-lm"],
                check=True,
            )
            subprocess.run([binary], check=True, timeout=120)

    def test_area(self):
        self.run_with(f"-I{LIBRARY}", LIBRARY / "area.c", TESTS / "test_area.c")

    def run_core(self, name):
        self.run_with(
            *(f"-I{path}" for path in (LIBRARY, CORE, CORE / "apple")),
            *("-isystem", ROOT / "rvx-sdk", "-Wno-int-to-pointer-cast"),
            *("-Wno-pointer-to-int-cast", LIBRARY / "area.c"),
            TESTS / name,
        )

    def test_covers(self):
        self.run_core("test_covers.c")

    def test_thumbnails(self):
        self.run_core("test_apple.c")

    def test_photo_albums(self):
        self.run_core("test_photos.c")

    def test_contact_photos(self):
        self.run_core("test_contacts.c")


if __name__ == "__main__":
    unittest.main()
