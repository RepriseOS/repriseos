# SPDX-License-Identifier: GPL-3.0-only
"""The SDK's version numbers agree, and Apple's settings and menu rows keep their ids."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import tomllib

ROOT = Path(__file__).resolve().parents[2]

# Extensions built since API 2.28 pass these numbers to the core.
STOCK_SETTINGS = [
    "SHUFFLE",
    "REPEAT",
    "SOUND_CHECK",
    "EQ",
    "VOLUME_LIMIT",
    "VOLUME_CEILING",
    "BACKLIGHT",
    "BRIGHTNESS",
    "CLICKER",
    "CLOCK_24H",
    "TIME_IN_TITLE",
    "DAYLIGHT_SAVING",
    "SORT_BY",
    "LANGUAGE",
    "AUDIOBOOK_SPEED",
    "RADIO_REGION",
    "TIME_ZONE",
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
        self.assertEqual(minor(r"RV_API := 2\.(\d+)", "rvx-sdk/rv_firmware.mk"), api)
        self.assertEqual(minor(r"RVX API 2\.(\d+)\.", "rvx-sdk/README.md"), api)
        core = tomllib.loads(text("rvx-sdk/core.toml"))
        for export in core["exports"]:
            with self.subTest(export=export["name"]):
                major, since = map(int, export["since"].split("."))
                self.assertEqual(major, 2)
                self.assertLessEqual(since, api)

    def test_accessory_exports_share_one_api(self):
        core = tomllib.loads(text("rvx-sdk/core.toml"))
        since = {
            entry["since"]
            for entry in core["exports"]
            if entry["name"].startswith("rv_accessory_")
        }
        self.assertEqual(since, {"2.38"})

    def test_accessory_layouts_keep_their_2_38_bytes(self):
        """Extensions built for 2.38 pass the same config and callbacks and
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
            _Static_assert(offsetof(struct rv_accessory_config, struct_size) == 0, "size");
            _Static_assert(offsetof(struct rv_accessory_callbacks, struct_size) == 0,
                           "size");
            _Static_assert(offsetof(struct rv_accessory_status, struct_size) == 0, "size");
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
        """Extensions built for 2.38 read the same status bytes."""
        core = tomllib.loads(text("rvx-sdk/core.toml"))
        since = {entry["name"]: entry["since"] for entry in core["exports"]}
        self.assertEqual(since["rv_pcm_status"], "2.38")
        check = """
            #include <stddef.h>
            #include "rv_pcm.h"
            _Static_assert(offsetof(struct rv_pcm_status, struct_size) == 0, "size");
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

    def test_ui_task_exports_are_declared(self):
        core = tomllib.loads(text("rvx-sdk/core.toml"))
        since = {entry["name"]: entry["since"] for entry in core["exports"]}
        header = text("rvx-sdk/rv_api.h")
        for name in ("rv_ui_post", "rv_ui_close"):
            with self.subTest(export=name):
                self.assertEqual(since[name], "2.38")
                self.assertIn(f"int ({name})(rv_extension_handle self,", header)

    def test_volume_files_are_declared(self):
        core = tomllib.loads(text("rvx-sdk/core.toml"))
        since = {entry["name"]: entry["since"] for entry in core["exports"]}
        self.assertEqual(since["rv_file_open_path"], "2.38")
        self.assertIn(
            "int (rv_file_open_path)(rv_extension_handle self, const char *path, "
            "struct rv_file **file);",
            text("rvx-sdk/rv_api.h"),
        )
        self.assertEqual(since["rv_file_size"], "2.38")
        self.assertIn(
            "int (rv_file_size)(rv_extension_handle self, struct rv_file *file, "
            "uint32_t *bytes);",
            text("rvx-sdk/rv_api.h"),
        )

    def test_cache_files_are_declared(self):
        core = tomllib.loads(text("rvx-sdk/core.toml"))
        since = {entry["name"]: entry["since"] for entry in core["exports"]}
        header = text("rvx-sdk/rv_api.h")
        for name in ("rv_cache_open", "rv_cache_delete", "rv_cache_list"):
            with self.subTest(export=name):
                self.assertEqual(since[name], "2.70")
                self.assertIn(
                    f"int ({name})(rv_extension_handle self, const char *name", header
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
            re.findall(r"^#define (RES_\w+_Item) ", text("rvx-sdk/osos-2.0.5.h"), re.M)
        )
        rows = re.findall(r"^#define (RV_\w+) (.*)$", text("rvx-sdk/rv_menus.h"), re.M)
        self.assertTrue(rows)
        for name, value in rows:
            with self.subTest(row=name):
                self.assertIn(value, header)


if __name__ == "__main__":
    unittest.main()
