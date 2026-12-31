# SPDX-License-Identifier: GPL-3.0-only
"""descriptor.py on modules built for the iPod from the SDK's headers."""

import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SDK = Path(__file__).resolve().parents[2] / "rvx-sdk"
sys.path.insert(0, str(SDK))
import descriptor  # noqa: E402
import manifest  # noqa: E402
import rvx  # noqa: E402

CC = shutil.which("arm-elf-eabi-gcc") or shutil.which("arm-none-eabi-gcc")

HEAD = """
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
static void act(const struct rv_context *ctx) { (void)ctx; }
static void draw(const struct rv_context *ctx, int w, int h) { (void)ctx, (void)w, (void)h; }
static void ready(void) { }
static const struct rv_setting settings[] = {RV_SETTING_BOOL(1, 5, 0)};
static const rv_text_id words[] = {5, 6};
static const struct rv_background empty;
"""
USED = """
RV_EXTENSION(RV_SETTINGS(settings), RV_SCREENS(screens), RV_ENTRIES(entries));
"""
SCREENS = """
static const struct rv_row rows[] = {
    RV_ROW_PUSH(5, "page"), RV_ROW_SETTING(5, 1), RV_ROW_ACTION(5, act)};
static const struct rv_screen screens[] = {
    RV_SCREEN_LIST("list", 5, rows), RV_SCREEN_TEXT("page", 5, words)};
"""
ENTRIES = """
static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_LEGAL, RV_ROW_PUSH(5, "list"))};
"""


@unittest.skipUnless(CC, "needs the ARM compiler")
class DescriptorTests(unittest.TestCase):
    def build(self, source, name="main"):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            (folder / "m.c").write_text(source)
            elf = folder / "m.elf"
            subprocess.run(
                [CC, "-mcpu=arm926ej-s", "-mthumb", "-mlong-calls", "-Os", "-std=c11"]
                + ["-ffreestanding", "-fno-common", "-nostdlib", f"-I{SDK}"]
                + ["-Wno-unused", str(folder / "m.c"), f"-Wl,-T,{SDK / 'rvx.lds'}"]
                + ["-Wl,--gc-sections", "-Wl,--emit-relocs", "-o", str(elf)],
                check=True,
            )
            prefix = CC[: -len("gcc")]
            subprocess.run(
                [prefix + "objcopy", "-O", "binary", str(elf), str(folder / "m.bin")],
                check=True,
            )
            symbols = {
                line.split()[2]: int(line.split()[0], 16)
                for line in subprocess.run(
                    [prefix + "nm", str(elf)],
                    check=True,
                    capture_output=True,
                    text=True,
                ).stdout.splitlines()
                if len(line.split()) == 3
            }
            return rvx.check_descriptor(
                symbols,
                (folder / "m.bin").read_bytes(),
                name,
                rvx.relocations(prefix, str(elf))[0],
            )

    def check(self, source, *others, listed=None):
        modules = [self.build(HEAD + source), *others]
        manifests = [(listed or {}).get(module.name, {}) for module in modules]
        descriptor.check("probe", modules, manifests)

    def refuses(self, message, source, *others, listed=None):
        with self.assertRaisesRegex(ValueError, message):
            self.check(source, *others, listed=listed)

    def test_offsets_are_those_of_the_header(self):
        asserts = [
            f'_Static_assert(sizeof(struct {name}) == {size}, "{name}");'
            for name, size in descriptor.SIZES.items()
        ] + [
            f'_Static_assert(offsetof(struct {name}, {field}) == {offset}, "{field}");'
            for name, fields in descriptor.OFFSETS.items()
            for field, offset in fields.items()
        ]
        self.build(
            HEAD
            + '#include "rv_interface.h"\n#include <stddef.h>\n'
            + "\n".join(asserts)
            + "RV_EXTENSION();"
        )

    def test_kinds_are_those_of_the_header(self):
        header = (SDK / "rv_api.h").read_text()
        body = re.search(r"enum rv_screen_kind \{(.*?)\n\};", header, re.S)[1]
        self.assertEqual(
            re.findall(r"^    RV_SCREEN_KIND_(\w+)", body, re.M),
            descriptor.SCREEN_KINDS,
        )

    def test_accepts_a_good_module(self):
        self.check(SCREENS + ENTRIES + USED)

    def test_accepts_tables_the_entry_fills_in(self):
        self.check(
            "static struct rv_screen screens[1]; static struct rv_menu_entry entries[1];"
            + USED
        )

    def test_refuses_mistakes_in_rows(self):
        for message, row in (
            ("opens 'gone', which no module declares", 'RV_ROW_PUSH(5, "gone")'),
            ("opens no screen", "{.kind = RV_ROW_KIND_PUSH}"),
            ("names the setting key 9, which main lacks", "RV_ROW_SETTING(5, 9)"),
            ("has no action", "{.kind = RV_ROW_KIND_ACTION}"),
            ("menu entry 0 has no kind", "{.label = 5}"),
            ("stock row goes in a list", "{.kind = RV_ROW_KIND_STOCK, .stock = 1}"),
        ):
            with self.subTest(message):
                self.refuses(
                    message,
                    SCREENS
                    + "static const struct rv_menu_entry entries[] = {{"
                    + f".menus = 1, .row = {row}}}}};"
                    + USED,
                )

    def test_refuses_mistakes_in_screens(self):
        for message, screen in (
            ("'x' has no kind", '{.id = "x"}'),
            (
                "'x' has no draw callback",
                '{.id = "x", .kind = RV_SCREEN_KIND_CANVAS}',
            ),
            ("needs 1 to 3 buttons", '{.id = "x", .kind = RV_SCREEN_KIND_DIALOG}'),
            (
                "opens on a button it lacks",
                'RV_SCREEN_DIALOG("x", 5, 5, 0, words, 0, .dialog.initial = 2)',
            ),
            ("has no message", 'RV_SCREEN_DIALOG("x", 5, 0, 0, words, 0)'),
            (
                "counts rows and has none",
                '{.id = "x", .kind = RV_SCREEN_KIND_LIST, .list.count = 1}',
            ),
            (
                "the background needs a kind",
                'RV_SCREEN_CANVAS("x", 5, draw, 0, .canvas.background = &empty)',
            ),
            (
                "counts paragraphs and has none",
                '{.id = "x", .kind = RV_SCREEN_KIND_TEXT, .text.count = 1}',
            ),
            (
                "two screens have the id 'x'",
                'RV_SCREEN_TEXT("x", 5, words), RV_SCREEN_TEXT("x", 5, words)',
            ),
            (
                "'x' names the setting key 9",
                '{.id = "x", .kind = RV_SCREEN_KIND_SLIDER, .choice.key = 9}',
            ),
        ):
            with self.subTest(message):
                self.refuses(
                    message,
                    f"static const struct rv_screen screens[] = {{{screen}}};"
                    + "RV_EXTENSION(RV_SETTINGS(settings), RV_SCREENS(screens));",
                )

    def test_refuses_mistakes_in_settings_and_entries(self):
        self.refuses(
            "two settings have the key 2",
            "static const struct rv_setting twice[] = {RV_SETTING_BOOL(2, 5, 0),"
            "RV_SETTING_BOOL(2, 5, 0)}; RV_EXTENSION(RV_SETTINGS(twice));",
        )
        self.refuses(
            "names no menu",
            "static const struct rv_menu_entry entries[] = {{.row = RV_ROW_ACTION(5, act)}};"
            "RV_EXTENSION(RV_ENTRIES(entries));",
        )

        self.refuses(
            "in Photos goes after",
            "static const struct rv_menu_entry entries[] = {"
            "RV_MENU_ENTRY(RV_MENU_PHOTOS, 1, RV_ROW_ACTION(5, act))};"
            "RV_EXTENSION(RV_ENTRIES(entries));",
        )
        self.refuses(
            "no .event callback",
            "RV_EXTENSION(RV_SETTINGS(settings));",
            listed={"main": {"events": ["song"]}},
        )

    def test_bindings(self):
        head = SCREENS.replace(
            "5, words)}", '5, words), RV_SCREEN_CANVAS("drawn", 5, draw, NULL)}'
        )
        for message, fields in (
            (None, 'RV_BIND(RV_PLACE_HOME, "drawn"), RV_BIND(RV_PLACE_RADIO, "drawn")'),
            (None, 'RV_BIND(RV_PLACE_HOME, "drawn", .setting = 1)'),
            ("which main lacks", 'RV_BIND(RV_PLACE_HOME, "drawn", .setting = 99)'),
            ("which is no canvas", 'RV_BIND(RV_PLACE_ALBUMS, "page")'),
            ("which is not declared", 'RV_BIND(RV_PLACE_ALBUMS, "gone")'),
            ("other than RV_PLACE_GAMES", 'RV_BIND(RV_PLACE_GAMES, "drawn")'),
            ("other than RV_PLACE_GAMES", 'RV_BIND(RV_PLACE_COUNT, "drawn")'),
            (
                "has a canvas already",
                'RV_BIND(RV_PLACE_MUSIC, "drawn"), RV_BIND(RV_PLACE_MUSIC, "drawn")',
            ),
        ):
            source = (
                '#include "rv_interface.h"\n'
                + head
                + f"static const struct rv_binding looks[] = {{{fields}}};"
                "RV_EXTENSION(RV_SETTINGS(settings), RV_SCREENS(screens), RV_BINDINGS(looks));"
            )
            with self.subTest(fields=fields):
                if message:
                    self.refuses(message, source)
                else:
                    self.check(source)

    def test_controls(self):
        head = (
            SCREENS.replace(
                "5, words)}", '5, words), RV_SCREEN_CANVAS("drawn", 5, draw, NULL)}'
            )
            + "static int value(const struct rv_context *ctx) { (void)ctx; return 0; }"
            "static void chosen(const struct rv_context *ctx, int v) { (void)ctx, (void)v; }"
        )
        for message, fields in (
            (None, ".values = words, .value_count = 2, .value = value, .set = chosen"),
            (None, '.screen = "drawn"'),
            (None, '.screen = "drawn", .kinds = 0x5'),
            ("which is no canvas", '.screen = "page"'),
            ("has both", '.screen = "page", .values = words, .value_count = 2'),
            ("which is not declared", '.screen = "gone"'),
            ("needs two or three values", ".values = words, .value_count = 4"),
            ("needs two or three values", ".label = 5"),
        ):
            source = (
                head + f"static const struct rv_control controls[] = {{{{{fields}}}}};"
                "RV_EXTENSION(RV_SETTINGS(settings), RV_SCREENS(screens), RV_CONTROLS(controls));"
            )
            with self.subTest(fields=fields):
                if message:
                    self.refuses(message, source)
                else:
                    self.check(source)

    def test_a_function_at_offset_0_is_set(self):
        source = (
            '__attribute__((target("arm"), section(".text.rv_module_entry")))'
            " static void first(const struct rv_context *c, int w, int h) {(void)c,(void)w,(void)h;}"
            "static const struct rv_screen screens[] = {"
            'RV_SCREEN_CANVAS("x", 5, first, 0)};'
            "RV_EXTENSION(RV_SCREENS(screens));"
        )
        self.check(source)

    def test_screens_of_another_module(self):
        push = (
            'static const struct rv_row rows[] = {RV_ROW_PUSH(5, "other")};'
            'static const struct rv_screen screens[] = {RV_SCREEN_LIST("list", 5, rows)};'
            "RV_EXTENSION(RV_SCREENS(screens));"
        )
        other = self.build(
            HEAD
            + 'static const struct rv_screen screens[] = {RV_SCREEN_TEXT("other", 5, words)};'
            + "RV_EXTENSION(RV_SCREENS(screens));",
            "editor",
        )
        self.check(push, other, listed={"editor": {"screens": ["other"]}})
        self.refuses(
            "editor: the manifest lists the screen 'gone'",
            push,
            other,
            listed={"editor": {"screens": ["gone"]}},
        )
        late = self.build(HEAD + "RV_EXTENSION(.ready = ready);", "editor")
        self.refuses("editor: ready belongs", push.replace("other", "list"), late)

    def test_main_is_the_default_module(self):
        document = {"id": "probe"}
        manifest.add_main(document)
        self.assertEqual(document["module"], [{"name": "main", "trigger": "always"}])
        document["module"] = [{"name": "editor", "trigger": "screen"}]
        manifest.add_main(document)
        manifest.add_main(document)
        self.assertEqual([m["name"] for m in document["module"]], ["main", "editor"])


if __name__ == "__main__":
    unittest.main()
