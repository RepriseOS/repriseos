# SPDX-License-Identifier: GPL-3.0-only

import re
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import tomllib

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "rvx-sdk"))
import manifest
import rvx
import translations

ROOT = Path(__file__).resolve().parents[2]


class NamedSites(unittest.TestCase):
    def test_packed_site_is_unchanged(self):
        site = dict(name="load", kind="vtable", argc=1)

        def pack(address, expected):
            return manifest.compile_site(
                dict(site, address=address, expected=expected), manifest.Strings()
            )

        self.assertEqual(
            pack("SITE_MusicLoadingTask_Run_slot", "ADDR_MusicLoadingTask_Run"),
            pack(0x0899417C, 0x081AEC04),
        )
        for bad in ("SITE_Unknown", "ADDR_MusicLoadingTask_Run", "0x0899417c"):
            with self.assertRaises(ValueError):
                pack(bad, 0x081AEC04)


MANIFEST = """id = "probe"
name = "Probe"
description = "d"
version = "1"
author = "a"
license = "GPL-3.0-only"
repository = "https://github.com/RepriseOS/repriseos"
category = "other"
api = "{api}"

[[module]]
name = "main"
trigger = "always"
"""


class PackTests(unittest.TestCase):
    def pack(self, api):
        with tempfile.TemporaryDirectory() as directory:
            toml = Path(directory) / "probe" / "manifest.toml"
            toml.parent.mkdir()
            toml.write_text(MANIFEST.format(api=api))
            rvx.pack(
                "", Path(directory) / "probe.rvx", toml, [], manifest.OLDEST_API, None
            )

    def test_refuses_a_manifest_below_the_layout_floor(self):
        for api in ("1.101", "2.49"):
            with (
                self.subTest(api),
                self.assertRaisesRegex(ValueError, 'set api = "3.0" or newer'),
            ):
                self.pack(api)

    def test_accepts_a_manifest_at_the_layout_floor(self):
        # Past the API checks the packer wants an ELF per module.
        with self.assertRaisesRegex(
            ValueError, "the manifest's modules are main, in that order"
        ):
            self.pack("3.0")

    def test_stale_literals_name_english_texts_but_not_content_folders(self):
        class Catalog:
            english = {"apps": "Apps", "off": "Off", "on": "On"}

        image = b"\0Apps\0Off\0On\0Offset\0"
        payload = rvx.MODULE.pack(len(image), 0, 0, 0, 0, 0, 0) + image
        self.assertEqual(rvx.stale_literals(payload, Catalog), ["Apps", "Off"])
        self.assertEqual(rvx.stale_literals(payload, Catalog, ["Apps"]), ["Off"])

    def test_refuses_the_folders_of_the_core(self):
        source = (ROOT / "core/runtime/loader/inspect.c").read_text()
        own = re.search(r"own\[\] = \{(.*?)\};", source, re.S)[1]
        self.assertEqual(set(re.findall(r'"(\w+)"', own)), manifest.CONTENT_RESERVED)
        self.assertIn("Cache", manifest.CONTENT_RESERVED)
        for folder in manifest.CONTENT_RESERVED:
            with self.subTest(folder=folder), self.assertRaises(ValueError):
                manifest.content_folders({"content": folder})

    def test_text_count_must_match_the_pool(self):
        class Catalog:
            count = 5

        def check(found):
            with patch.object(rvx, "symbols", return_value=found):
                rvx.check_text_count("", "main.elf", Catalog)

        check({translations.COUNT_SYMBOL: 5})
        with self.assertRaisesRegex(ValueError, "built with 4 text ids.*has 5"):
            check({translations.COUNT_SYMBOL: 4})
        with self.assertRaisesRegex(ValueError, "carries no"):
            check({})


class RepositoryTests(unittest.TestCase):
    def compile(self, repository):
        document = tomllib.loads(MANIFEST.format(api="3.0"))
        if repository is None:
            del document["repository"]
        else:
            document["repository"] = repository
        return manifest.compile_manifest(document)

    def test_accepts_an_https_url_up_to_the_report_limit(self):
        self.compile("https://" + "a" * 159)

    def test_refuses_other_repositories(self):
        for value in (
            None,
            "",
            "http://example.org",
            "https://",
            "https://" + "a" * 160,
        ):
            with self.subTest(value), self.assertRaisesRegex(ValueError, "repository"):
                self.compile(value)


class CategoryTests(unittest.TestCase):
    def header(self, api="3.0", **change):
        document = {**tomllib.loads(MANIFEST.format(api=api)), **change}
        for key in [k for k, v in change.items() if v is None]:
            del document[key]
        return manifest.HEADER.unpack_from(manifest.compile_manifest(document))

    def test_codecs_is_six_and_display_seven(self):
        self.assertEqual(self.header(category="codecs")[-4], 6)
        self.assertEqual(self.header(category="display")[-4], 7)

    def test_library_has_the_flag_and_no_category(self):
        header = self.header(
            category=None, library=True, exports=["probe_f"], stability="beta"
        )
        self.assertEqual((header[3], header[-4]), (manifest.LIBRARY | 2, 0))

    def test_refuses_bad_categories_and_libraries(self):
        cases = {
            "unknown category": {"category": "fx"},
            "retired library value": {"category": "library"},
            "missing category": {"category": None},
            "library with a category": {"library": True, "exports": ["probe_f"]},
            "library not a boolean": {"library": "yes"},
        }
        for name, change in cases.items():
            with self.subTest(name), self.assertRaises(ValueError):
                self.header(**change)


class WeakImportTests(unittest.TestCase):
    LIBRARY = {"id": "codec", "library": True, "exports": ["codec_open"]}
    CORE = {
        "id": manifest.CORE_LIBRARY_ID,
        "library": True,
        "exports": [
            {"name": "rv_old", "since": "3.0"},
            {"name": "rv_new", "since": "3.1"},
        ],
    }

    def weak(self, api, **lists):
        user = {"id": "probe", "api": api, "libraries": lists}
        return manifest.weak_names(user, [self.LIBRARY, self.CORE])

    def test_exports_newer_than_the_api_are_weak(self):
        self.assertEqual(self.weak("3.0", required=["codec"]), {"rv_new"})
        self.assertEqual(self.weak("3.1", required=["codec"]), set())

    def test_an_optional_librarys_exports_are_weak(self):
        self.assertEqual(self.weak("3.1", optional=["codec"]), {"codec_open"})


class ManifestCreditsTests(unittest.TestCase):
    DOCUMENT = tomllib.loads(MANIFEST.format(api="3.0"))

    def test_license_is_the_sdks(self):
        for spdx in ("MIT", "GPL-3.0-or-later", "Apache-2.0"):
            with (
                self.subTest(spdx),
                self.assertRaisesRegex(ValueError, "includes the GPL-3.0-only SDK"),
            ):
                manifest.compile_manifest({**self.DOCUMENT, "license": spdx})

    def test_credits_files(self):
        self.assertIn(
            "MANIFEST_CREDITS := \n", manifest.makefile(self.DOCUMENT, "/nonexistent")
        )
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "credits.toml").write_text(
                '[package]\ncopyright = ["2026 Me"]\nnotice_file = "NOTES"\n'
                '[[part]]\nname = "x"\nlicense = "OFL-1.1"\n'
                'license_file = "licences/OFL.txt"\nnotice_file = "NOTES"\n'
            )
            self.assertIn(
                "MANIFEST_CREDITS := credits.toml NOTES licences/OFL.txt\n",
                manifest.makefile(self.DOCUMENT, folder),
            )
            (Path(folder) / "credits.toml").write_text(
                '[package]\ncopyright = ["2026 Me"]\nnotice_file = "my notes"\n'
            )
            with self.assertRaisesRegex(ValueError, "credits.toml my notes: no spaces"):
                manifest.makefile(self.DOCUMENT, folder)

    def test_the_credits_keys_are_not_manifest_keys(self):
        for key, value in (
            ("notice", "NOTICE"),
            ("copyright", ["2026 Me"]),
            ("license_files", ["LICENSE"]),
        ):
            with self.subTest(key), self.assertRaisesRegex(ValueError, key):
                manifest.compile_manifest({**self.DOCUMENT, key: value})

    def test_assets_take_no_entry_name_of_the_packer(self):
        for name in (manifest.NOTICE_ENTRY, manifest.LICENSE_ENTRY):
            with (
                self.subTest(name),
                self.assertRaisesRegex(ValueError, "the packer's name"),
            ):
                manifest.assets(
                    {**self.DOCUMENT, "asset": [{"name": name, "file": "NOTICE"}]}
                )


if __name__ == "__main__":
    unittest.main()
