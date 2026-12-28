# SPDX-License-Identifier: GPL-3.0-only
"""Run the firmware licence splitter against packed and legacy UTF-8 files."""

import subprocess
import tempfile
import unittest
from pathlib import Path

INFO = Path(__file__).resolve().parents[2] / "core/runtime/overlays/info"


class LicencePages(unittest.TestCase):
    def test_paginate(self):
        source = (INFO / "info.c").read_text()
        header = (INFO / "info.h").read_text()
        limits = "".join(
            line
            for line in header.splitlines(True)
            if line.startswith("#define LICENCE_PARTS")
        )
        limits += source[
            source.index("#define PART_BYTES") : source.index("static char line[")
        ]
        splitter = source[
            source.index("static void split_body") : source.index("static void push(")
        ]
        program = (
            """
#include <stdio.h>
typedef unsigned int u32;
static char *info_body;
"""
            + limits
            + splitter
            + r"""
int main(void) {
    char input[(144 << 10) + LICENCE_PARTS];
    input[fread(input, 1, 144 << 10, stdin)] = 0;
    info_body = input;
    split_body();
    if (part_count > LICENCE_PARTS) return 1;
    for (u32 i = 0; i < part_count; i++) {
        if (i) putchar(0);
        fputs(parts[i], stdout);
    }
}
"""
        )
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "split"
            subprocess.run(
                ["cc", "-x", "c", "-", "-o", str(exe)],
                input=program.encode(),
                check=True,
            )
            for raw in (
                b"a" * 24000,
                b"a" * 24001,
                b"\f".join([b"x" * 24000] * 6),
                b"a" + "🎵".encode() * 36863 + b"end",
                (b"x" * 22976 + b"\n") * 6 + b"tail",
                b"\f" * 10 + b"tail",
                b"x" * (144 << 10),
            ):
                with self.subTest(length=len(raw)):
                    result = subprocess.check_output([exe], input=raw)
                    pages = result.split(b"\0")
                    for page in pages:
                        self.assertLessEqual(len(page), 24000)
                        page.decode()
                    self.assertEqual(
                        b"".join(pages).replace(b"\n", b""),
                        raw.replace(b"\f", b"").replace(b"\n", b""),
                    )
                    if raw.count(b"\f") == 5:
                        self.assertEqual(pages, raw.split(b"\f"))
