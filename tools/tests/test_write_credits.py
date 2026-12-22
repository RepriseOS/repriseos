# SPDX-License-Identifier: GPL-3.0-only
import subprocess
import sys
import unittest
from pathlib import Path

import tomllib

ROOT = Path(__file__).resolve().parents[2]


class WriteCreditsTests(unittest.TestCase):
    def test_firmware_notice_matches_the_on_device_roster(self):
        folder = ROOT / "payload/rvx"
        roster = tomllib.loads((folder / "contributors.toml").read_text())
        credits = tomllib.loads((folder / "credits.toml").read_text())
        maintainers = roster["maintainers"]["firmware"]
        expected = [
            f"{name} (Maintainer)" if name in maintainers else name
            for name in roster["firmware"]
        ]
        self.assertEqual(credits["package"]["contributors"], expected)

    def test_the_written_files_match_their_credits(self):
        run = subprocess.run(
            [sys.executable, "-B", str(ROOT / "tools/write_credits.py"), "--check"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
