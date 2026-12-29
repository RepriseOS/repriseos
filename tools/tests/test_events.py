# SPDX-License-Identifier: GPL-3.0-only
"""The delivery of events and the ring of ended tracks."""

import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LIBRARY = ROOT / "core/runtime/libraries/events"
TESTS = Path(__file__).resolve().parent / "events"


class EventTests(unittest.TestCase):
    def run_with(self, sanitizer):
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / "events"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-g", "-O1"]
                + [f"-fsanitize={sanitizer}", "-fno-sanitize-recover=all"]
                + [f"-I{LIBRARY}", f"-I{TESTS}", "-isystem", ROOT / "rvx-sdk"]
                + [LIBRARY / "events.c", LIBRARY / "track_ring.c"]
                + [*sorted(TESTS.glob("*.c")), "-o", binary],
                check=True,
            )
            subprocess.run([binary], check=True, timeout=60, stdout=subprocess.DEVNULL)

    def test_events(self):
        self.run_with("address,undefined")

    def test_two_tasks(self):
        self.run_with("thread")


if __name__ == "__main__":
    unittest.main()
