# SPDX-License-Identifier: GPL-3.0-only
"""The battery percentage worked out from the voltage."""

import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LIBRARY = ROOT / "core/runtime/libraries/battery"
TESTS = Path(__file__).resolve().parent / "battery"


class BatteryTests(unittest.TestCase):
    def test_estimate(self):
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / "estimate"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-g", "-O1"]
                + ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
                + [f"-I{LIBRARY}", LIBRARY / "estimate.c", TESTS / "test_estimate.c"]
                + ["-o", binary],
                check=True,
            )
            subprocess.run([binary], check=True, timeout=60)


if __name__ == "__main__":
    unittest.main()
