# SPDX-License-Identifier: GPL-3.0-only
"""The queue of the core library player against a model of Apple's player."""

import re
import subprocess
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / "rvx-sdk"
LIBRARY = ROOT / "core/runtime/libraries/player"
MODEL = Path(__file__).resolve().parent / "player"
# Objects that hold pointers: twice as wide on the host.
WIDENED = (
    "MediaBrowser_",
    "MediaEntry_",
    "MediaItem_",
    "MediaList_",
    "MediaListView_",
    "MediaOrder_",
    "MediaPlayer_",
    "MediaRecord_",
    "NativeString_",
    "TrackData_",
)
FLAGS = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-g", "-O1"]
FLAGS += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
# The SDK's own memcpy and the rest stay apart from the host's.
LIBC = ["-ffreestanding", "-fno-builtin", "-fno-sanitize=all"]
LIBC += [f"-D{name}=sdk_{name}" for name in ("memcpy", "memmove", "memset", "memcmp")]


def widen(match):
    name, value = match.groups()
    if not name.startswith(WIDENED):
        return match[0]
    return f"#define {name} {int(value, 16) * 2:#x}"


class PlayerQueueTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.work = Path(directory.name)
        header = (SDK / "osos-2.0.5.h").read_text()
        (cls.work / "osos-2.0.5.h").write_text(
            re.sub(r"#define (\w+) (0x[0-9a-f]+)\b", widen, header)
        )
        for name in ("rv_api.h", "rv_text.h", "rv_libc.h", "rv_media.h", "rv_player.h"):
            (cls.work / name).write_text((SDK / name).read_text())
        sources = [*LIBRARY.glob("queue_*.c"), *MODEL.glob("*.c")]
        with ThreadPoolExecutor(4) as pool:
            objects = list(pool.map(cls.compile, sources))
        objects.append(cls.compile(SDK / "rv_libc.c", LIBC))
        cls.shared = [o for o in objects if not o.name.startswith("test_")]

    @classmethod
    def compile(cls, source, flags=()):
        out = cls.work / f"{source.stem}.o"
        folders = [f"-I{folder}" for folder in (cls.work, LIBRARY, MODEL)]
        subprocess.run(
            ["cc", *FLAGS, *flags, *folders, "-c", source, "-o", out], check=True
        )
        return out

    def program(self, name):
        binary = self.work / name
        parts = [self.work / f"{name}.o", *self.shared]
        subprocess.run(["cc", *FLAGS, *parts, "-o", binary], check=True)
        subprocess.run([binary], check=True, timeout=60, stdout=subprocess.DEVNULL)

    def test_play_once_ids(self):
        self.program("test_ids")

    def test_items(self):
        self.program("test_items")

    def test_edits_and_generations(self):
        self.program("test_queue")

    def test_play_options_and_selections(self):
        self.program("test_play")


if __name__ == "__main__":
    unittest.main()
