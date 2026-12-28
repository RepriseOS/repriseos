# SPDX-License-Identifier: GPL-3.0-only
"""Offline checks of the search for Apple's resource image."""

import ctypes
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
SECTOR = 512
FOUND, MISSING, UNREADABLE = range(3)
READ = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint8))
IMAGES = [b"crsr", b"soso", b"dpua", b"hsah"]


def firmware(block, images=IMAGES, tag=b"!ATA", length=0x5000000):
    """The start of a firmware partition, as in Apple's update packages."""
    data = bytearray(0x4000 + 2 * block)
    data[0x100:0x108] = b"]ih[" + struct.pack("<I", 0x4000)
    for i, name in enumerate(images):
        struct.pack_into(
            "<4s4sIII", data, 0x4000 + block + i * 40, tag, name, 0, 0x6000, length
        )
    return bytes(data)


def mbr_disk(block, entries, partitions):
    disk = {0: bytearray(SECTOR)}
    disk[0][510:] = b"\x55\xaa"
    for i, (kind, start, count) in enumerate(entries):
        struct.pack_into("<4xB3xII", disk[0], 446 + 16 * i, kind, start, count)
    for start, data in partitions:
        place(disk, start * block, data)
    return disk


def map_disk(block, entries, partitions):
    disk = {}
    place(disk, 0, b"ER" + struct.pack(">HI", block, 100000))
    for i, (name, start, count) in enumerate(entries, 1):
        entry = b"PM\0\0" + struct.pack(">III", len(entries), start, count)
        place(disk, i * block, entry.ljust(48, b"\0") + name)
    for start, data in partitions:
        place(disk, start * block, data)
    return disk


def place(disk, offset, data):
    for at in range(0, len(data), SECTOR):
        disk[(offset + at) // SECTOR] = data[at : at + SECTOR].ljust(SECTOR, b"\0")


class ResourcesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        library = Path(cls.tmp.name) / "resources.so"
        subprocess.run(
            ["cc", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror"]
            + [HERE / "resources.c", "-o", library],
            check=True,
        )
        cls.lib = ctypes.CDLL(str(library))
        cls.lib.resources_find.argtypes = [READ, ctypes.c_uint64, ctypes.c_void_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def find(self, disk, bad=(), sectors=1 << 30):
        def read(lba, out):
            if lba in bad:
                return -1
            self.assertLess(lba, sectors)
            ctypes.memmove(out, bytes(disk.get(lba, bytes(SECTOR))), SECTOR)
            return 0

        buffer = ctypes.create_string_buffer(SECTOR)
        return self.lib.resources_find(READ(read), sectors, buffer)

    def test_finds_the_image_on_windows_and_mac_formatted_disks(self):
        for block in [512, 1024, 2048, 4096]:
            for kind in [0, 0x3F]:
                for data in [0x0B, 0x0C, 0xAF]:
                    with self.subTest(block=block, kind=kind, data=data):
                        disk = mbr_disk(
                            block,
                            [(kind, 8, 23373), (data, 23381, 81920)],
                            [(8, firmware(block))],
                        )
                        self.assertEqual(self.find(disk), FOUND)

    def test_finds_a_firmware_partition_listed_second(self):
        disk = mbr_disk(
            4096,
            [(0x0C, 49278, 48013697), (0x3F, 63, 49152)],
            [(63, firmware(4096))],
        )
        self.assertEqual(self.find(disk), FOUND)

    def test_finds_the_image_through_an_apple_partition_map(self):
        for block in [512, 4096]:
            for name in [b"Apple_MDFW", b"apple_mdfw"]:
                entries = [
                    (b"Apple_partition_map", 1, 63),
                    (name, 64, 24576),
                    (b"Apple_HFS", 24640, 70000),
                ]
                disk = map_disk(block, entries, [(64, firmware(block))])
                self.assertEqual(self.find(disk), FOUND)
        self.assertEqual(self.find(map_disk(4096, entries[::2], [])), MISSING)

    def test_accepts_the_nand_tag_and_a_later_directory_entry(self):
        for data in [
            firmware(4096, tag=b"DNAN"),
            firmware(4096, images=IMAGES[::-1]),
        ]:
            disk = mbr_disk(4096, [(0, 8, 23373)], [(8, data)])
            self.assertEqual(self.find(disk), FOUND)

    def test_reports_a_disk_formatted_without_the_firmware_partition(self):
        self.assertEqual(self.find(mbr_disk(512, [(0x0C, 2048, 90000)], [])), MISSING)
        four = [(0x0C, 2048 * i, 2048) for i in range(1, 5)]
        self.assertEqual(self.find(mbr_disk(512, four, [])), MISSING)

    def test_reports_an_erased_or_incomplete_firmware_partition(self):
        for data in [
            b"",
            firmware(4096, images=IMAGES[1:]),
            firmware(4096, images=[]),
            firmware(4096, length=0),
        ]:
            disk = mbr_disk(4096, [(0, 8, 23373), (0x0B, 23381, 81920)], [(8, data)])
            self.assertEqual(self.find(disk), MISSING)

    def test_a_failed_read_is_not_a_missing_image(self):
        disk = mbr_disk(4096, [(0, 8, 23373)], [(8, firmware(4096))])
        for lba in [0, 64, 64 + 40]:
            self.assertEqual(self.find(disk, bad=[lba]), UNREADABLE)

    def test_a_failed_read_at_another_block_size_does_not_hide_the_image(self):
        disk = mbr_disk(4096, [(0, 8, 23373)], [(8, firmware(4096))])
        self.assertEqual(self.find(disk, bad=[8, 16, 32]), FOUND)

    def test_stays_inside_the_disk(self):
        disk = mbr_disk(4096, [(0, 0xFFFFFFF0, 16)], [])
        self.assertEqual(self.find(disk, sectors=1 << 20), MISSING)
        disk = mbr_disk(4096, [(0, 8, 23373)], [(8, firmware(4096))])
        self.assertEqual(self.find(disk, sectors=100), MISSING)


HARNESS = """
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include "layout.h"
#include "resources.h"
#define UPLOAD_INSPECT 2u
#define IF_MD(a, b)
#define UPLOAD_RESULT (&result)
static struct disk_layout layout;
struct storage_probe upload_probe;
struct layout_attempt upload_attempts[LAYOUT_ATTEMPTS];
static struct { uint32_t overwrite; } upload_config;
static struct { uint32_t state; int32_t rc; } result;
static int fault;
static unsigned reads;
void upload_drop_cached_block(void) {}
static int ata_read_sectors(uint32_t lba, unsigned count, void *out) {
    (void)count;
    memset(out, 0, 512);
    if (!lba) memcpy((char *)out + 510, "\\x55\\xaa", 2);
    ++reads;
    if (fault == 2 && reads % 2) ((char *)out)[7] = 1;
    return fault == 1 ? -9 : 0;
}
static void upload_fail(int rc) { result.rc = rc; }
CHECK_CODE
int check(unsigned mode, unsigned state, int rc, int with_fault, unsigned used) {
    upload_config.overwrite = mode; result.state = state; result.rc = rc;
    fault = with_fault; reads = 0; upload_probe.count = used; layout.error = 0;
    errno = 2;
    check_resources(1000);
    return result.rc;
}
unsigned layout_error(void) { return layout.error; }
unsigned read_count(void) { return reads; }
int error_number(void) { return errno; }
"""


class CheckTests(unittest.TestCase):
    """check_resources in main.c, on a disk without the image."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        root = Path(cls.tmp.name)
        main = (HERE / "main.c").read_text()

        def part(start, end):
            return main[main.index(start) : main.index(end)]

        code = part(
            "static struct layout_attempt *new_attempt", "static int read_layout_sector"
        ) + part("/* Reads twice", "static void return_to_dfu(void) __attribute__")
        (root / "check.c").write_text(HARNESS.replace("CHECK_CODE", code))
        subprocess.run(
            ["cc", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror", f"-I{HERE}"]
            + [root / "check.c", HERE / "resources.c", "-o", root / "check.so"],
            check=True,
        )
        cls.lib = ctypes.CDLL(str(root / "check.so"))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_only_the_inspection_before_an_install_fails(self):
        self.assertEqual(self.lib.check(2, 4, 0, 0, 0), -356)
        self.assertEqual(self.lib.layout_error(), 28)
        self.assertEqual(self.lib.error_number(), 0)
        for mode in [0, 1, 3, 4, 5, 8]:
            self.assertEqual(self.lib.check(mode, 4, 0, 0, 0), 0, mode)
            self.assertEqual(self.lib.read_count(), 0)

    def test_an_earlier_failure_stays(self):
        self.assertEqual(self.lib.check(2, 4, -322, 0, 0), -322)
        self.assertEqual(self.lib.read_count(), 0)

    def test_failed_and_inconsistent_reads_let_the_install_continue(self):
        for used in [0, 20]:
            for fault in [1, 2]:
                self.assertEqual(self.lib.check(2, 4, 0, fault, used), 0)
                self.assertEqual(self.lib.layout_error(), 29)
            self.assertEqual(self.lib.check(2, 4, 0, 0, used), -356)


if __name__ == "__main__":
    unittest.main()
