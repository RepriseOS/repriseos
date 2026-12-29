# SPDX-License-Identifier: GPL-3.0-only
"""Read theme files of format 8 with the Info screens' reader."""

import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

RVX = Path(__file__).resolve().parents[2] / "core/runtime"
SOURCE = (RVX / "overlays/info/packages.c").read_text()

HARNESS = r"""
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "loader/assets.h"
typedef uint32_t u32;
typedef struct { const char *path; struct entry classic; } Pkg;
struct osos_path { const char *text; };
struct package { Pkg *pkg; char file[33]; };
struct meta { char name[48], version[32], author[64], license[32], repository[168]; };
enum { THEMES };
#define LICENCE_PARTS 7
static int opened;
static const char *file_path;
static int osos_file_open(const struct osos_path *path, int mode, void **file)
{
    (void)mode;
    *file = fopen(path->text, "rb");
    opened += *file != NULL;
    return !*file;
}
static void osos_file_close(void *file) { opened--; fclose(file); }
static int osos_file_seek(void *file, u32 at, int from) { (void)from; return fseek(file, at, SEEK_SET); }
static int osos_file_read(void *file, void *out, u32 n, u32 *got) { *got = fread(out, 1, n, file); return 0; }
static void osos_path_init(struct osos_path *path, const char *text) { path->text = text; }
static void path_of(struct osos_path *path, u32 which, const char *name, const char *suffix)
{
    (void)which, (void)name, (void)suffix;
    path->text = file_path;
}
static void *rvx_alloc(void *pkg, u32 n) { (void)pkg; return malloc(n); }
static void rvx_free(void *pkg, void *p) { (void)pkg; free(p); }
static void info_release(char **p) { free(*p); *p = NULL; }
static u32 rvx_hash(const char *s)
{
    u32 h = 2166136261u;
    while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}
int rvx_decode(const uint8_t *, uint32_t, uint8_t *, uint32_t);
static const struct entry *extension_entry(const Pkg *p, const char *name) { (void)name; return &p->classic; }
"""

# path, id or "", base: the metadata and both texts, one per line.
MAIN = r"""
int main(int argc, char **argv)
{
    static Pkg pkg;
    struct package package = {0};
    struct meta m;
    char *text = NULL;
    (void)argc;
    file_path = pkg.path = argv[1];
    pkg.classic.offset = (u32)atoi(argv[3]);
    if (argv[2][0]) strcpy(package.file, argv[2]);
    else package.pkg = &pkg;
    if (!theme_meta(&package, &m)) { puts("refused"); return opened; }
    printf("%s|%s|%s|%s|%s\n", m.name, m.version, m.author, m.license, m.repository);
    for (int i = 0; i < 2; i++) {
        int ok = theme_text(&package, i ? "license" : "notice", &text);
        printf("%s\n", ok ? text : "none");
        info_release(&text);
    }
    return opened;
}
"""


def cut(start, end):
    return SOURCE[SOURCE.index(start) : SOURCE.index(end)]


def fnv1a(name):
    value = 2166136261
    for byte in name.encode():
        value = (value ^ byte) * 16777619 & 0xFFFFFFFF
    return value


def literals(data):
    """An lz stream of literal bytes."""
    return b"".join(b"\0" + data[i : i + 8] for i in range(0, len(data), 8))


def theme(sections, count=None, version=8, theme_id=b"dusk"):
    """A theme file; `sections` are (name, codec, decoded bytes)."""
    offset = 428 + 24 * len(sections)
    table = body = b""
    for name, codec, data in sections:
        stored = literals(data) if codec else data
        table += struct.pack(
            "<I4B4I",
            fnv1a(name),
            1,
            codec,
            0,
            0,
            offset + len(body),
            len(stored),
            len(data),
            zlib.crc32(data),
        )
        body += stored + bytes(-len(stored) % 4)
    count = len(sections) if count is None else count
    head = struct.pack(
        "<IHHI8s32s48s32s64s32s168s32s",
        0x30545652,
        version,
        count,
        0,
        b"",
        theme_id,
        "Dämmerung".encode(),
        b"1.2",
        b"Ada",
        b"MIT",
        b"https://example.org/dusk",
        b"",
    )
    checked = head + table[: 24 * count]
    head = head[:8] + struct.pack("<I", zlib.crc32(checked)) + head[12:]
    return (head + table + body).ljust(800, b"\0")


NOTICE, LICENSE = b"Made by Ada.", b"MIT License\n\nPermission is granted."
FILE = theme(
    [
        ("light", 0, b"pack"),
        ("notice", 0, NOTICE),
        ("future", 9, b"later"),
        ("license", 1, LICENSE),
    ]
)
SHOWN = (
    "Dämmerung|1.2|Ada|MIT|https://example.org/dusk\n"
    + NOTICE.decode()
    + "\n"
    + LICENSE.decode()
    + "\n"
).encode()


# The firmware's CRC-32 for the host.
FIRMWARE_CRC = """
static u32 firmware_crc32(u32 crc, const uint8_t *p, u32 n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = crc >> 1 ^ (0xedb88320u & -(crc & 1));
    }
    return ~crc;
}
#define ADDR_Zlib_Crc32 firmware_crc32
"""


class ThemeReader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        cls.reader = Path(cls.folder.name) / "reader"
        program = (
            HARNESS
            + FIRMWARE_CRC
            + cut("#define MAX_TEXT", "static const char *const folders")
            + cut("static u32 crc32", "static uint8_t lower")
            + cut("void info_copy_field", "char *info_put")
            + cut("static int read_exact", "/* A whole file as text. */")
            + cut("/* Whether id `id`", "/* Games and apps */")
            + MAIN
        )
        subprocess.run(
            [
                "cc",
                "-fsanitize=address,undefined",
                "-I",
                RVX,
                "-x",
                "c",
                "-",
                RVX / "loader/compression.c",
                "-o",
                cls.reader,
            ],
            input=program.encode(),
            check=True,
        )

    def read(self, data, name="dusk", base=0):
        path = Path(self.folder.name) / "theme"
        path.write_bytes(bytes(base) + data)
        # The exit status is the number of files left open.
        return subprocess.check_output([self.reader, path, name, str(base)])

    def test_file(self):
        self.assertEqual(self.read(FILE), SHOWN)

    def test_inside_a_package(self):
        self.assertEqual(self.read(FILE, name="", base=1236), SHOWN)

    def test_texts_missing(self):
        shown = self.read(theme([("dark", 0, b"pack")])).splitlines()
        self.assertEqual(shown[1:], [b"none", b"none"])

    def test_damaged_text(self):
        at = FILE.index(NOTICE)
        damaged = FILE[:at] + b"X" + FILE[at + 1 :]
        self.assertEqual(self.read(damaged).splitlines()[1], b"none")

    def test_refused(self):
        sections = [("light", 0, b"pack")]
        for reason, data in {
            "format 7": theme(sections, version=7),
            "no sections": theme(sections, count=0),
            "too many sections": theme(sections * 13),
            "checksum": FILE[:60] + b"X" + FILE[61:],
            "another name": theme(sections, theme_id=b"dusk2"),
            "shorter name": theme(sections, theme_id=b"dus"),
            "short file": FILE[:400],
        }.items():
            with self.subTest(reason):
                self.assertEqual(self.read(data), b"refused\n")

    def test_unterminated_id(self):
        data = theme([("light", 0, b"pack")], theme_id=b"d" * 32)
        self.assertEqual(self.read(data, name="d" * 32), b"refused\n")
