# SPDX-License-Identifier: GPL-3.0-only
"""Read PodBox Arcade games (.pbg) with the Info screens' reader."""

import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

INFO = Path(__file__).resolve().parents[2] / "core/runtime/overlays/info"
PACKAGES = (INFO / "packages.c").read_text()

HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
#define INFO_CART_ID 17
struct meta { char name[48], version[32], author[64], license[32], repository[168]; };
static int osos_file_seek(void *file, u32 at, int from) { (void)from; return fseek(file, at, SEEK_SET); }
static int osos_file_read(void *file, void *out, u32 n, u32 *got) { *got = fread(out, 1, n, file); return 0; }
static int osos_file_size(void *file, u32 *size) { fseek(file, 0, SEEK_END); *size = ftell(file); return 0; }
"""

MAIN = r"""
int main(int argc, char **argv)
{
    struct meta m = {0};
    char id[INFO_CART_ID];
    FILE *file = fopen(argv[1], "rb");
    (void)argc;
    if (!info_cart_meta(file, &m, id)) { puts("refused"); return 0; }
    printf("%s|%s|%s|%s\n", id, m.name, m.version, m.author);
    return 0;
}
"""


def chunk(tag, data):
    return (
        tag + struct.pack("<I", len(data)) + data + struct.pack("<I", zlib.crc32(data))
    )


def text(tag, value):
    return struct.pack("<BH", tag, len(value)) + value


HEAD = chunk(b"PBG1", bytes(12) + bytes.fromhex("0123456789abcdef"))
META = text(1, "Späß".encode()) + text(2, b"Ada") + text(3, b"1.2") + text(4, b"Help")
SHOWN = "0123456789abcdef|Späß|1.2|Ada\n".encode()


class CartReader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        cls.reader = Path(cls.folder.name) / "reader"
        start = PACKAGES.index("void info_copy_field")
        source = (INFO / "cart.c").read_text().replace('#include "info.h"', "")
        program = (
            HARNESS
            + PACKAGES[start : PACKAGES.index("char *info_put", start)]
            + source
            + MAIN
        )
        subprocess.run(
            ["cc", "-fsanitize=address,undefined", "-x", "c", "-", "-o", cls.reader],
            input=program.encode(),
            check=True,
        )

    def read(self, data):
        path = Path(self.folder.name) / "game.pbg"
        path.write_bytes(data)
        return subprocess.run(
            [self.reader, path], stdout=subprocess.PIPE, check=True
        ).stdout

    def test_file(self):
        self.assertEqual(self.read(HEAD + chunk(b"META", META)), SHOWN)
        other = chunk(b"PALS", b"x" * 50)
        self.assertEqual(self.read(HEAD + other + chunk(b"META", META)), SHOWN)

    def test_without_texts(self):
        shown = b"0123456789abcdef|||\n"
        self.assertEqual(self.read(HEAD), shown)
        self.assertEqual(self.read(HEAD + chunk(b"META", b"")), shown)

    def test_long_name(self):
        name = "x" * 46 + "ü" * 40
        shown = self.read(HEAD + chunk(b"META", text(1, name.encode())))
        self.assertEqual(shown.decode().split("|")[1], "x" * 46)

    def test_control_characters(self):
        shown = self.read(HEAD + chunk(b"META", text(1, b"a\nb\0c")))
        self.assertEqual(shown.split(b"|")[1], b"a b c")

    def test_refused(self):
        for data in (b"", b"PBG1", HEAD[:30], b"XBG1" + HEAD[4:], chunk(b"PBG1", b"1")):
            with self.subTest(data=data):
                self.assertEqual(self.read(data), b"refused\n")

    def test_damaged(self):
        whole = HEAD + chunk(b"META", META)
        for size in range(len(HEAD), len(whole)):
            self.read(whole[:size])
        for at in range(len(HEAD) + 4, len(HEAD) + 24):
            self.read(whole[:at] + b"\xff" + whole[at + 1 :])


if __name__ == "__main__":
    unittest.main()
