# SPDX-License-Identifier: GPL-3.0-only
"""The SDK's version numbers agree, and Apple's settings and menu rows keep their ids."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import tomllib

ROOT = Path(__file__).resolve().parents[2]

# Extensions built since API 3.0 pass these numbers to the core.
STOCK_SETTINGS = [
    "NONE",
    "SHUFFLE",
    "REPEAT",
    "SOUND_CHECK",
    "EQ",
    "VOLUME_LIMIT",
    "VOLUME_CEILING",
    "AUDIOBOOK_SPEED",
    "RADIO_REGION",
    "BACKLIGHT",
    "BRIGHTNESS",
    "CLICKER",
    "CLOCK_24H",
    "TIME_IN_TITLE",
    "TIME_ZONE",
    "DAYLIGHT_SAVING",
    "SORT_BY",
    "LANGUAGE",
]


def text(path):
    return (ROOT / path).read_text(encoding="utf-8")


def minor(pattern, path):
    return int(re.search(pattern, text(path)).group(1))


class SdkApiTests(unittest.TestCase):
    def test_versions_agree(self):
        api = minor(r"#define RV_API_MINOR (\d+)", "rvx-sdk/rv_api.h")
        self.assertEqual(
            minor(
                r"RVX_API = \(RVX_API_MAJOR << 16\) \| (\d+),",
                "core/runtime/internal.h",
            ),
            api,
        )
        self.assertEqual(minor(r"RV_API := 3\.(\d+)", "rvx-sdk/rv_firmware.mk"), api)
        self.assertEqual(minor(r"RVX API 3\.(\d+)\.", "rvx-sdk/README.md"), api)
        core = tomllib.loads(text("rvx-sdk/core.toml"))
        for export in core["exports"]:
            with self.subTest(export=export["name"]):
                major, since = map(int, export["since"].split("."))
                self.assertEqual(major, 3)
                self.assertLessEqual(since, api)

    def test_accessory_layouts_keep_their_bytes(self):
        """Extensions built for 3.0 pass the same config and callbacks and
        read the same status bytes: the serial line shares the vendor replies'
        bytes, and each struct starts with its size."""
        check = """
            #include <stddef.h>
            #include "rv_accessory.h"
            _Static_assert(sizeof(struct rv_accessory_config) == 172, "config");
            _Static_assert(offsetof(struct rv_accessory_config, serial) ==
                           offsetof(struct rv_accessory_config, vendor), "serial");
            _Static_assert(sizeof(struct rv_accessory_serial) <=
                           sizeof(((struct rv_accessory_config *)0)->vendor), "union");
            _Static_assert(offsetof(struct rv_accessory_config, size) == 0, "size");
            _Static_assert(offsetof(struct rv_accessory_callbacks, size) == 0,
                           "size");
            _Static_assert(offsetof(struct rv_accessory_status, size) == 0, "size");
            _Static_assert(offsetof(struct rv_accessory_status, rate) == 40, "status");
            _Static_assert(sizeof(struct rv_accessory_status) == 48, "status");
        """
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "layout.c"
            source.write_text(check, encoding="utf-8")
            subprocess.run(
                [
                    "cc",
                    "-std=c11",
                    "-fsyntax-only",
                    "-I",
                    str(ROOT / "rvx-sdk"),
                    str(source),
                ],
                check=True,
            )

    def test_pcm_status_starts_with_its_size(self):
        """Extensions built for 3.0 read the same status bytes."""
        check = """
            #include <stddef.h>
            #include "rv_pcm.h"
            _Static_assert(offsetof(struct rv_pcm_status, size) == 0, "size");
            _Static_assert(offsetof(struct rv_pcm_status, underruns) == 16, "status");
            _Static_assert(sizeof(struct rv_pcm_status) == 20, "status");
        """
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "layout.c"
            source.write_text(check, encoding="utf-8")
            subprocess.run(
                [
                    "cc",
                    "-std=c11",
                    "-fsyntax-only",
                    "-I",
                    str(ROOT / "rvx-sdk"),
                    str(source),
                ],
                check=True,
            )

    def test_item_and_system_helpers(self):
        """The helpers over Apple's calls check their item, cut texts, free the
        string and read 16-bit numbers without the bits above them."""
        with tempfile.TemporaryDirectory() as directory:
            program = Path(directory) / "helpers"
            # The host's pointers are twice as wide as the iPod's.
            for name in ("rv_api.h", "rv_libc.h", "rv_media.h", "rv_system.h"):
                (Path(directory) / name).write_text(text(f"rvx-sdk/{name}"))
            (Path(directory) / "osos-2.0.5.h").write_text(
                re.sub(
                    r"#define ((?:MediaItem|NativeString)_\w+) (0x[0-9a-f]+)",
                    lambda match: f"#define {match[1]} {int(match[2], 16) * 2:#x}",
                    text("rvx-sdk/osos-2.0.5.h"),
                )
            )
            subprocess.run(
                [
                    "cc",
                    "-std=c11",
                    "-Wall",
                    "-Werror",
                    "-I",
                    directory,
                    "-I",
                    str(ROOT / "rvx-sdk"),
                    str(ROOT / "tools/tests/test_sdk_helpers.c"),
                    "-o",
                    str(program),
                ],
                check=True,
            )
            subprocess.run([str(program)], check=True)

    def test_menu_structs_start_with_their_size(self):
        """The caller owns them, so the core tells an older caller by the size."""
        check = """
            #include <stddef.h>
            #include "rv_contacts.h"
            #include "rv_interface.h"
            #include "rv_photos.h"
            _Static_assert(offsetof(struct rv_menu_row, size) == 0, "row");
            _Static_assert(offsetof(struct rv_menu_row, item) == 4, "row");
            _Static_assert(sizeof(struct rv_menu_row) == 12 + 4 * sizeof(void *) +
                           (sizeof(void *) == 8 ? 4 : 0), "row");
            _Static_assert(offsetof(struct rv_indicator_info, size) == 0, "indicator");
            _Static_assert(sizeof(struct rv_indicator_info) == 4 * sizeof(void *),
                           "indicator");
            _Static_assert(offsetof(struct rv_contact_field, size) == 0, "contact");
            _Static_assert(sizeof(struct rv_contact_field) == 8 + 2 * sizeof(void *),
                           "contact");
            _Static_assert(offsetof(struct rv_photo_album, size) == 0, "album");
            _Static_assert(sizeof(struct rv_photo_album) == 8 + sizeof(void *),
                           "album");
        """
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "layout.c"
            source.write_text(check, encoding="utf-8")
            subprocess.run(
                [
                    "cc",
                    "-std=c11",
                    "-fsyntax-only",
                    "-I",
                    str(ROOT / "rvx-sdk"),
                    str(source),
                ],
                check=True,
            )

    def test_ui_task_exports_are_declared(self):
        header = text("rvx-sdk/rv_api.h")
        for name in ("rv_ui_post", "rv_ui_close"):
            with self.subTest(export=name):
                self.assertIn(f"int ({name})(rv_extension_handle self,", header)

    def test_files_are_declared(self):
        self.assertIn(
            "int (rv_file_open)(rv_extension_handle self, const char *name, "
            "enum rv_file_mode mode,\n                   struct rv_file **file);",
            text("rvx-sdk/rv_api.h"),
        )
        self.assertIn(
            "int (rv_file_size)(rv_extension_handle self, struct rv_file *file, "
            "uint32_t *bytes);",
            text("rvx-sdk/rv_api.h"),
        )

    def test_stock_settings_keep_their_ids(self):
        body = re.search(
            r"enum rv_stock_setting \{(.*?)\};", text("rvx-sdk/rv_api.h"), re.S
        )
        code = re.sub(r"/\*.*?\*/", "", body[1], flags=re.S)
        names = re.findall(r"RV_STOCK_SETTING_(\w+)\s*,", code)
        self.assertNotIn("=", code)
        self.assertEqual(names[: len(STOCK_SETTINGS)], STOCK_SETTINGS)

    def test_menu_rows_name_their_items(self):
        header = set(
            re.findall(
                r"^#define (RES_\w+_Item) ",
                text("rvx-sdk/osos-2.0.5.h"),
                re.M,
            )
        )
        rows = re.findall(r"^#define (RV_\w+) (.*)$", text("rvx-sdk/rv_menus.h"), re.M)
        self.assertTrue(rows)
        for name, value in rows:
            with self.subTest(row=name):
                self.assertIn(value, header)


if __name__ == "__main__":
    unittest.main()
