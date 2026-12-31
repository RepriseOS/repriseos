# SPDX-License-Identifier: GPL-3.0-only
"""Sanitized host checks for native payload contracts."""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


@unittest.skipUnless(shutil.which("cc"), "Host C compiler is required")
class PayloadTests(unittest.TestCase):
    def test_native_contracts(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory(prefix="payload-test-") as temporary:
            directory = Path(temporary)
            # The build generates it; the fixtures use none of its texts.
            (directory / "translations.h").touch()
            # The build generates these too: the core exports nothing here.
            (directory / "rvx_libraries.inc").write_text("#define RVX_LIBRARIES 1\n")
            (directory / "rvx_core_exports.inc").touch()
            (directory / "rvx_reprise_exports.inc").touch()
            for name in (
                "media_menus",
                "ui_visibility",
                "rvx_compression",
                "rvx_assets",
                "rvx_bitmaps",
                "store",
                "osos_handoff",
                "storage",
                "reprise_directory",
                "music_location",
                "memory",
                "rvx_pool",
                "recovery",
                "panic_backlight",
                "rvx_crash",
                "rvx_trial",
                "rvx_button_opens",
                "rvx_look",
                "rvx_push",
                "rvx_prepare",
                "rvx_row_data",
                "rvx_ranges",
                "rvx_log",
                "osos_file_open",
                "rvx_names",
                "rvx_files",
                "rvx_async",
                "rvx_memory",
                "rvx_ui_timer",
                "rvx_dark_timers",
                "rvx_link",
                "rvx_lock_draw",
                "rvx_recording_draw",
                "rvx_radio",
                "rvx_slideshow",
                "rvx_pop_to",
                "rvx_screen_input",
                "rvx_page_input",
                "rvx_layer_moves",
                "rvx_drawn_moves",
                "rvx_apple_pages",
                "rvx_contact_page",
                "rvx_note_pages",
                "rvx_alarm_page",
                "rvx_apple_slider",
                "stock_replace",
                "rvx_locked",
                "media_lists",
                "rvx_calendar",
                "rvx_search",
                "rvx_view",
                "rvx_clocks",
                "rvx_alarms",
                "rvx_canvas_tick",
                "rvx_gfx_read",
                "rvx_paragraph",
                "rvx_glyphs",
                "rvx_disk_usage",
                "rvx_asset_files",
                "rvx_fat_names",
                "rvx_fat_info",
                "rvx_library_step",
                "rvx_stock_settings",
                "rvx_settings",
                "rvx_contacts",
            ):
                with self.subTest(fixture=name):
                    executable = directory / name
                    subprocess.run(
                        [
                            "cc",
                            "-std=c11",
                            "-Wall",
                            "-Wextra",
                            "-Werror",
                            "-fsanitize=address,undefined",
                            "-g",
                            "-I",
                            str(root / "core"),
                            "-I",
                            str(root / "core/apple"),
                            "-I",
                            str(root / "rvx-sdk"),
                            "-I",
                            str(directory),
                            "-I",
                            str(Path(__file__).parent / "fixtures"),
                            str(Path(__file__).parent / "fixtures" / f"{name}.c"),
                            "-o",
                            str(executable),
                            "-lm",
                        ],
                        check=True,
                    )
                    subprocess.run([str(executable)], check=True)
