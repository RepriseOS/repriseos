# SPDX-License-Identifier: GPL-3.0-only
import unittest
from pathlib import Path

import tomllib

ROOT = Path(__file__).resolve().parents[2]


class CoreCreditsTests(unittest.TestCase):
    def test_credits_list_the_firmware_contributors(self):
        roster = tomllib.loads((ROOT / "contributors.toml").read_text())
        credits = tomllib.loads((ROOT / "credits.toml").read_text())
        maintainers = roster["maintainers"]["firmware"]
        expected = [
            f"{name} (Maintainer)" if name in maintainers else name
            for name in roster["firmware"]
        ]
        self.assertEqual(credits["package"]["contributors"], expected)


if __name__ == "__main__":
    unittest.main()
