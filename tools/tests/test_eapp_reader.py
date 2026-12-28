# SPDX-License-Identifier: GPL-3.0-only
"""Find files in single-file eApp packages (.eapp) with the Info screens' reader."""

import io
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path

INFO = Path(__file__).resolve().parents[2] / "core/runtime/overlays/info"

HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint32_t u32;
static int osos_file_seek(void *file, u32 at, int from) { (void)from; return fseek(file, at, SEEK_SET); }
static int osos_file_read(void *file, void *out, u32 n, u32 *got) { *got = fread(out, 1, n, file); return 0; }
static int osos_file_size(void *file, u32 *size) { fseek(file, 0, SEEK_END); *size = ftell(file); return 0; }
static void *rvx_alloc(void *owner, u32 n) { (void)owner; return malloc(n); }
static void rvx_free(void *owner, void *p) { (void)owner; free(p); }
"""

# Reads any number of packages, each a length and its bytes, in one run.
MAIN = r"""
int main(int argc, char **argv)
{
    u32 n;
    (void)argc;
    while (fread(&n, 4, 1, stdin) == 1) {
        void *data = malloc(n + 1);
        if (fread(data, 1, n, stdin) != n) return 1;
        FILE *file = tmpfile();
        fwrite(data, 1, n, file);
        u32 bytes = 0;
        if (info_eapp_find(file, argv[1], &bytes)) {
            char *text = malloc(bytes + 1);
            text[fread(text, 1, bytes, file)] = 0;
            printf("%u %s\n", bytes, text);
            free(text);
        } else puts("none");
        fclose(file);
        free(data);
    }
    return 0;
}
"""


def package(files, method=zipfile.ZIP_STORED, comment=b"", pad=0):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", method) as archive:
        for name, data in files.items():
            info = zipfile.ZipInfo(name)
            info.compress_type = method
            if pad:
                info.extra = b"\x35\xd9" + pad.to_bytes(2, "little") + bytes(pad)
            archive.writestr(info, data)
            info.extra = b""
        archive.comment = comment
    return out.getvalue()


FILES = {"Manifest.plist": b"<plist/>", "sub/NOTICE": b"other", "NOTICE": b"mine"}


class EappReader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        cls.reader = Path(cls.folder.name) / "reader"
        source = (INFO / "eapp.c").read_text().replace('#include "info.h"', "")
        subprocess.run(
            ["cc", "-fsanitize=address,undefined", "-x", "c", "-", "-o", cls.reader],
            input=(HARNESS + source + MAIN).encode(),
            check=True,
        )

    def find(self, name, *packages):
        data = b"".join(len(p).to_bytes(4, "little") + p for p in packages)
        run = subprocess.run(
            [self.reader, name], input=data, stdout=subprocess.PIPE, check=True
        )
        return run.stdout.decode(errors="replace").splitlines()

    def test_found(self):
        plain, padded = package(FILES), package(FILES, pad=300)
        self.assertEqual(self.find("NOTICE", plain, padded), ["4 mine"] * 2)
        self.assertEqual(self.find("notice", plain), ["4 mine"])
        self.assertEqual(self.find("COPYING", plain), ["none"])
        self.assertEqual(self.find("NOTICE", package({"NOTICE": b""})), ["0 "])

    def test_refused(self):
        packed = package({"NOTICE": b"a" * 99}, zipfile.ZIP_DEFLATED)
        noted = package(FILES, comment=b"x")
        self.assertEqual(self.find("NOTICE", b"", b"PK", packed, noted), ["none"] * 4)

    def test_one_packed_file(self):
        out = io.BytesIO(package(FILES))
        with zipfile.ZipFile(out, "a", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("other", b"a" * 99)
        self.assertEqual(self.find("NOTICE", out.getvalue()), ["none"])

    def test_damaged(self):
        whole = package(FILES, pad=8)
        cut = [whole[:n] for n in range(len(whole))]
        flipped = [
            whole[:i] + bytes([whole[i] ^ bit]) + whole[i + 1 :]
            for i in range(len(whole))
            for bit in (1, 0x80, 0xFF)
        ]
        self.assertEqual(self.find("NOTICE", *cut), ["none"] * len(cut))
        self.find("NOTICE", *flipped)


if __name__ == "__main__":
    unittest.main()
