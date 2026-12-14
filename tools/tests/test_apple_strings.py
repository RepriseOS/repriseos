# SPDX-License-Identifier: GPL-3.0-only
"""Apple strings for new languages: the file checks and the packed asset."""

import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "rvx-sdk"))
import apple_strings

ENGLISH = {0x81: "Lorem", 0xAB: "%B %-d, %Y", 0x0DAD02B1: "%d ipsum", 0x0DAD0A13: ""}
HEAD = '[language]\nname = "Українська"\nlocale = "uk_UA"\n\n[strings]\n'


def write(text, name="uk.toml"):
    directory = tempfile.TemporaryDirectory()
    path = Path(directory.name) / name
    path.write_text(text, encoding="utf-8")
    return directory, path


class AppleStringsTests(unittest.TestCase):
    def errors(self, text):
        directory, path = write(text)
        with directory:
            return apple_strings.check(path, ENGLISH)

    def errors_all(self, files):
        directory = tempfile.TemporaryDirectory()
        with directory:
            paths = []
            for name, text in files.items():
                path = Path(directory.name) / name
                path.write_text(text, encoding="utf-8")
                paths.append(path)
            return apple_strings.check_all(paths, ENGLISH)

    def test_a_good_file_passes(self):
        text = (
            HEAD
            + '81 = "Січень"\nab = "%-d %B %Y"\ndad02b1 = "%d хвилин"\ndad0a13 = ""\n'
        )
        self.assertEqual(self.errors(text), [])

    def test_the_language_table_is_required_and_checked(self):
        self.assertIn(
            "uk.toml: no [language] table", self.errors('[strings]\n81 = "x"\n')
        )
        errors = self.errors(
            '[language]\nname = ""\nlocale = "xx_YY"\nbase = "xx_XX"\n'
        )
        self.assertTrue(any("name must be" in e for e in errors))
        self.assertTrue(any("base must be" in e for e in errors))

    def test_a_script_is_an_iso_15924_code(self):
        self.assertEqual(self.errors(HEAD.replace("\n\n", '\nscript = "Hebr"\n\n')), [])
        for script in ('"hebr"', '"Hebrew"', "1"):
            errors = self.errors(HEAD.replace("\n\n", f"\nscript = {script}\n\n"))
            self.assertTrue(any("script must be" in e for e in errors), script)

    def test_two_files_cannot_share_a_locale_or_name(self):
        errors = self.errors_all({"uk.toml": HEAD, "uk2.toml": HEAD})
        self.assertTrue(any("also in uk.toml" in e for e in errors))

    def test_a_variant_needs_its_apple_row_named(self):
        variant = (
            '[language]\nname = "Deutsch (Schweiz)"\nlocale = "de_CH"\nbase = "de_DE"\n'
        )
        errors = self.errors_all({"de_CH.toml": variant})
        self.assertTrue(any("names no row for its base de_DE" in e for e in errors))
        regions = 'de_DE = "Deutsch (Deutschland)"\nen_US = "English (US)"\n'
        self.assertEqual(
            self.errors_all({"de_CH.toml": variant, "regions.toml": regions}), []
        )

    def test_a_new_language_with_a_base_is_no_variant(self):
        files = {
            "uk.toml": HEAD.replace(
                'locale = "uk_UA"', 'locale = "uk_UA"\nbase = "ru_RU"'
            )
        }
        self.assertEqual(self.errors_all(files), [])

    def test_apple_locales_take_no_file_of_their_own(self):
        text = '[language]\nname = "Deutsch (D)"\nlocale = "de_DE"\n'
        self.assertTrue(
            any("regions.toml names its row" in e for e in self.errors(text))
        )
        self.assertTrue(
            any(
                "no locale of Apple" in e
                for e in self.errors_all({"regions.toml": 'xx_YY = "X"\n'})
            )
        )

    def test_ids_must_be_english_strs(self):
        self.assertIn(
            "uk.toml: 99 is no Str of Apple's English", self.errors(HEAD + '99 = "x"\n')
        )
        self.assertTrue(
            any("lowercase hex" in e for e in self.errors(HEAD + 'AB = "x"\n'))
        )
        self.assertTrue(
            any("unknown tables" in e for e in self.errors(HEAD + "[other]\n"))
        )

    def test_printf_conversions_match_english(self):
        self.assertTrue(
            any(
                "English reads" in e for e in self.errors(HEAD + 'dad02b1 = "хвилин"\n')
            )
        )
        self.assertTrue(
            any("English reads" in e for e in self.errors(HEAD + 'dad02b1 = "%s хв"\n'))
        )

    def test_date_templates_may_reorder_but_not_invent(self):
        self.assertEqual(self.errors(HEAD + 'ab = "%Y-%m-%d"\n'), [])
        self.assertTrue(
            any("date template" in e for e in self.errors(HEAD + 'ab = "%Q"\n'))
        )

    def test_empty_text_only_where_english_is_empty(self):
        self.assertIn("uk.toml: 81 is empty", self.errors(HEAD + '81 = ""\n'))

    def test_characters_beyond_the_bmp_are_refused(self):
        self.assertTrue(any("U+FFFF" in e for e in self.errors(HEAD + '81 = "😀"\n')))

    def test_pool_is_a_rom_resource_image(self):
        data = apple_strings.pool({0x0DAD02B1: "b", 0x81: "ab"})
        version, index, types = struct.unpack_from("<III", data)
        self.assertEqual((version, types, index), (3, 1, 28 + 24))
        self.assertEqual(
            struct.unpack_from("<IIII", data, 12), (apple_strings.STR_TYPE, 2, 0, 28)
        )
        found = {}
        for i in range(2):
            rid, offset, size = struct.unpack_from("<III", data, 28 + 12 * i)
            self.assertEqual(offset % 4, 0)
            found[rid] = data[index + offset : index + offset + size]
        self.assertEqual(found, {0x81: b"ab\0", 0x0DAD02B1: b"b\0"})

    def test_the_asset_lists_languages_by_name(self):
        directory, path = write(HEAD + '81 = "Січень"\n')
        with directory:
            other = Path(directory.name) / "be.toml"
            other.write_text(
                '[language]\nname = "Беларуская"\nlocale = "be_BY"\nbase = "ru_RU"\n'
                'script = "Cyrl"\n'
            )
            data = apple_strings.pack([path, other])
        magic, count, listed = struct.unpack_from("<III", data)
        self.assertEqual((magic, count), (apple_strings.MAGIC, 2))
        locale, base, name, offset, size, script = struct.unpack_from(
            "<8s8sIII4s", data, 12
        )
        self.assertEqual(
            (locale.rstrip(b"\0"), base.rstrip(b"\0"), script),
            (b"be_BY", b"ru_RU", b"Cyrl"),
        )
        self.assertEqual(data[name : data.index(b"\0", name)].decode(), "Беларуская")
        self.assertEqual(data[offset : offset + size], apple_strings.pool({}))
        self.assertLess(name, listed)
        locale, _, _, offset, size, script = struct.unpack_from("<8s8sIII4s", data, 44)
        self.assertEqual((locale.rstrip(b"\0"), script), (b"uk_UA", b"\0" * 4))
        self.assertEqual(offset % 4, 0)
        self.assertEqual(
            data[offset : offset + size], apple_strings.pool({0x81: "Січень"})
        )

    def test_rows_with_a_shipping_variant_come_first_without_a_bank(self):
        directory = tempfile.TemporaryDirectory()
        with directory:
            root = Path(directory.name)
            (root / "de_CH.toml").write_text(
                '[language]\nname = "Deutsch (Schweiz)"\nlocale = "de_CH"\nbase = "de_DE"\n'
            )
            (root / "de_AT.toml").write_text(
                '[language]\nname = "Deutsch (Österreich)"\nlocale = "de_AT"\nbase = "de_DE"\n'
            )
            (root / "regions.toml").write_text(
                'de_DE = "Deutsch (Deutschland)"\nen_US = "English (US)"\n'
            )
            data = apple_strings.pack(sorted(root.iterdir()))
        self.assertEqual(struct.unpack_from("<I", data, 4)[0], 3)
        records = [
            struct.unpack_from("<8s8sIII4s", data, 12 + 32 * i) for i in range(3)
        ]
        self.assertEqual(
            [r[0].rstrip(b"\0") for r in records], [b"de_DE", b"de_AT", b"de_CH"]
        )
        self.assertEqual((records[0][1].rstrip(b"\0"), records[0][4]), (b"", 0))
        self.assertEqual(
            data[records[0][2] : data.index(b"\0", records[0][2])].decode(),
            "Deutsch (Deutschland)",
        )

    def test_strip_takes_out_quoting_comments(self):
        text = '[strings]\n# 81 = ""  # "Lorem"\nab = "%Y #1"  # "dolor"\n# kept\n'
        self.assertEqual(apple_strings.quoting_comments(text), [2, 3])
        self.assertEqual(apple_strings.strip(text), '[strings]\nab = "%Y #1"\n# kept\n')
        self.assertTrue(
            any(
                ":6: a comment quotes text" in e
                for e in self.errors(HEAD + '# 81 = ""  # "Lorem"\n')
            )
        )

    def test_pseudo_text_keeps_conversions(self):
        self.assertEqual(apple_strings.pseudo_text("%d Songs"), "%d Šöñgš··")


if __name__ == "__main__":
    unittest.main()
