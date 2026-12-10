# SPDX-License-Identifier: GPL-3.0-only
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class WriteCreditsTests(unittest.TestCase):
    def test_the_written_files_match_their_credits(self):
        run = subprocess.run(
            [sys.executable, "-B", str(ROOT / "tools/write_credits.py"), "--check"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
