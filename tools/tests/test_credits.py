# SPDX-License-Identifier: GPL-3.0-only
"""credits.toml: the checks, the Notice and Licence pages, the reflow and the
bundled texts."""

import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "rvx-sdk"))
import credits
import manifest
import rvx

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "rvx-sdk"
GPL3 = credits.bundled("gpl-3.0")
GPL3_TITLE, _, GPL3_BODY = GPL3.partition("\n\n")
MIT = credits.bundled("mit")
MIT_BODY = MIT.partition("\n\n")[2]
RULE = credits.RULE_LINE

CROSSFEED = """\
[package]
copyright = ["2026 Your Name", "RepriseOS contributors"]
notice = \"\"\"
Simple is Jan Meier's passive crossfeed circuit.
\"\"\"

[[part]]
name = "Rockbox crossfeed"
by = "Thom Johansen, Bertrik Sikken and Michael Sevakis"
source = "github.com/Rockbox/rockbox, lib/rbcodec/dsp/crossfeed.c"
used_for = "the crossfeed effect"
license = "GPL-2.0-or-later"
copyright = ["2006 Thom Johansen", "2010 Bertrik Sikken", "2012 Michael Sevakis"]
notice = "Modified by Your Name, 2026."

[[part]]
name = "Rockbox shelf filter"
by = "Thom Johansen"
source = "github.com/Rockbox/rockbox, lib/rbcodec/dsp/dsp_filter.c, filter_shelf_coefs"
used_for = "the Custom filter design"
license = "GPL-2.0-or-later"
copyright = ["2006-2007 Thom Johansen"]

[[part]]
name = "RepriseOS equalizer audio and canvas code"
by = "lgreitis"
source = "github.com/RepriseOS/repriseos, payload/eq_audio.c and payload/eq_canvas.c \
(dbc0e6f, d640115, 93f6a45), in the SDK's rv_audio.h and rv_canvas.c"
used_for = "the settings handoff, the crossfade and the editor's drawing"
license = "GPL-3.0-only"
copyright = ["RepriseOS contributors"]
"""

FLAT = """\
[package]
copyright = ["2026 Your Name"]
license = "GPL-3.0-only"

[[part]]
name = "Cupertino Icons"
by = "Vladimir Kharlampidi"
source = "github.com/flutter/packages, CupertinoIcons.ttf"
used_for = "the glyphs of the artwork"
license = "MIT"
copyright = ["2016 Vladimir Kharlampidi"]

[[part]]
name = "Inter"
by = "The Inter Project Authors"
source = "github.com/rsms/inter, Inter Medium"
used_for = "the dial numerals and the Language preview's greetings, as images of the text"
license = "OFL-1.1"
license_file = "LICENSE.inter"
"""
# An OFL file in the shape of Inter's, its terms cut short.
INTER = (
    "Copyright (c) 2016 The Inter Project Authors (https://github.com/rsms/inter)\n\n"
    "This Font Software is licensed under the SIL Open Font License, Version 1.1.\n"
    "This license is copied below, and is also available with a FAQ at:\n"
    "http://scripts.sil.org/OFL\n\n"
    "-----------------------------------------------------------\n"
    "SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007\n"
    "-----------------------------------------------------------\n\n"
    + "PREAMBLE\nThe goals of the Open Font License (OFL) are to stimulate worldwide\n"
    "development of collaborative font projects.\n\n" * 12
)

GAME = """\
[package]
copyright = ["2026 Your Name"]
license = "GPL-3.0-only"

[[part]]
name = "Rockbox 2048"
by = "Franklin Wei"
source = "github.com/Rockbox/rockbox, apps/plugins/2048.c and \
apps/plugins/bitmaps/native/_2048_tiles.48x48x24.bmp"
used_for = "the game, the tile artwork and the icon cut from it"
license = "GPL-2.0-or-later"
copyright = ["2014 Franklin Wei"]
notice = "Rockbox's 2048 is a clone of 2048 by Gabriele Cirulli."

[[part]]
name = "Rockbox high score table"
by = "Linus Nielsen Feltzing"
source = "github.com/Rockbox/rockbox, apps/plugins/lib/highscore.c"
used_for = "the high score table"
license = "GPL-2.0-or-later"
copyright = ["2005 Linus Nielsen Feltzing"]
"""
RUNTIME = {
    "name": "eApp SDK runtime",
    "by": "RepriseOS contributors",
    "source": "github.com/RepriseOS/eapp-sdk, runtime/",
    "used_for": "the runtime every eApp links",
    "license": "MIT",
    "copyright": ["2026 RepriseOS contributors"],
}
PACKAGE = '[package]\ncopyright = ["2026 Me"]\n'


class Folder:
    """A temporary folder holding credits.toml and the files it names."""

    def __init__(self, text, files=None):
        self.temp = tempfile.TemporaryDirectory()
        self.path = Path(self.temp.name)
        (self.path / "credits.toml").write_text(text, encoding="utf-8")
        for name, data in (files or {}).items():
            file = self.path / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(data if isinstance(data, bytes) else data.encode())

    def __enter__(self):
        return self.path / "credits.toml"

    def __exit__(self, *exc):
        self.temp.cleanup()


def extension(path, **options):
    return credits.render(
        path,
        kind="extension",
        name=options.pop("name", "Crossfeed"),
        project="RepriseOS",
        repository="https://github.com/RepriseOS/extensions",
        fixed_license="GPL-3.0-only",
        **options,
    )


def eapp(path, **options):
    return credits.render(
        path,
        kind="game",
        name=options.pop("name", "2048"),
        project="RepriseOS",
        repository="https://github.com/RepriseOS/homebrew",
        **options,
    )


class SampleTests(unittest.TestCase):
    def test_write_makes_notice_and_license_files_and_checks_them(self):
        with Folder(CROSSFEED) as path:
            Path(path).with_name("manifest.toml").write_text(
                'name = "Crossfeed"\nrepository = "https://github.com/RepriseOS/extensions"\n'
            )
            self.assertEqual(len(credits.write_files(path, kind="extension")), 2)
            folder = Path(path).parent
            self.assertIn(
                "The licence texts are in the LICENSE file.",
                (folder / "NOTICE").read_text(),
            )
            self.assertTrue((folder / "LICENSE").read_text().startswith("GNU GENERAL"))
            self.assertEqual(
                credits.write_files(path, kind="extension", check_only=True), []
            )
            (folder / "NOTICE").write_text("old")
            self.assertEqual(
                len(credits.write_files(path, kind="extension", check_only=True)), 1
            )

    def test_contributors_follow_the_licence_paragraph(self):
        text = '[package]\ncopyright = ["2026 Your Name"]\ncontributors = ["lgreitis (Maintainer)", "paviro"]\nnotice = "A note."\n'
        with Folder(text) as path:
            notice, _, _ = extension(path)
        self.assertIn(
            "Source: github.com/RepriseOS/extensions\n\n"
            "Contributors:\nlgreitis (Maintainer)\npaviro\n\nA note.\n",
            notice.decode(),
        )
        with Folder(text) as path:
            _, licence, _ = extension(path)
        self.assertNotIn("Contributors:", licence.decode())
        with Folder(
            text.replace('["lgreitis (Maintainer)", "paviro"]', '"paviro"')
        ) as path:
            with self.assertRaises(credits.CreditsError):
                extension(path)

    def test_crossfeed(self):
        with Folder(CROSSFEED) as path:
            notice, licence, moved = extension(path)
        self.assertEqual(moved, {})
        self.assertEqual(
            notice.decode(),
            "Copyright (C) 2026 Your Name\n"
            "Copyright (C) RepriseOS contributors\n\n"
            "GPL-3.0-only. Provided as is, without warranty of any kind.\n\n"
            "Source: github.com/RepriseOS/extensions\n\n"
            "Simple is Jan Meier's passive crossfeed circuit.\n\n"
            "Rockbox crossfeed by Thom Johansen, Bertrik Sikken and Michael Sevakis. "
            "Source: github.com/Rockbox/rockbox, lib/rbcodec/dsp/crossfeed.c. "
            "Used for the crossfeed effect. GPL-2.0-or-later, used here under GPL-3.0-only. "
            "Modified by Your Name, 2026.\n\n"
            "Rockbox shelf filter by Thom Johansen. "
            "Source: github.com/Rockbox/rockbox, lib/rbcodec/dsp/dsp_filter.c, "
            "filter_shelf_coefs. Used for the Custom filter design. "
            "GPL-2.0-or-later, used here under GPL-3.0-only.\n\n"
            "RepriseOS equalizer audio and canvas code by lgreitis. "
            "Source: github.com/RepriseOS/repriseos, payload/eq_audio.c and "
            "payload/eq_canvas.c (dbc0e6f, d640115, 93f6a45), in the SDK's rv_audio.h "
            "and rv_canvas.c. Used for the settings handoff, the crossfade and the "
            "editor's drawing. GPL-3.0-only.\n\n"
            "The licence texts are on the Licence page.\n",
        )
        # The GPL text once, in two parts; the second starts with the heading.
        body = GPL3_BODY.split("\n\n")
        cut = next(
            i
            for i, p in enumerate(body)
            if p.startswith("You may not impose any further")
        )
        self.assertEqual(
            licence.decode(),
            "GNU GENERAL PUBLIC LICENSE\nVersion 3, 29 June 2007\n\n"
            "Crossfeed\n"
            "Copyright (C) 2026 Your Name\n"
            "Copyright (C) RepriseOS contributors\n\n"
            "Rockbox crossfeed\n"
            "Copyright (C) 2006 Thom Johansen\n"
            "Copyright (C) 2010 Bertrik Sikken\n"
            "Copyright (C) 2012 Michael Sevakis\n\n"
            "Rockbox shelf filter\n"
            "Copyright (C) 2006-2007 Thom Johansen\n\n"
            "RepriseOS equalizer audio and canvas code\n"
            "Copyright (C) RepriseOS contributors\n\n"
            + "\n\n".join(body[:cut])
            + "\fGNU General Public License v3.0 (continued)\n\n"
            + "\n\n".join(body[cut:])
            + "\n",
        )

    def test_flat_as_a_theme(self):
        with Folder(FLAT, {"LICENSE.inter": INTER}) as path:
            notice, licence, _ = credits.render(
                path,
                kind="theme",
                name="Flat",
                project="RepriseOS",
                repository="https://github.com/you/flat",
            )
        self.assertEqual(
            notice.decode(),
            "Copyright (C) 2026 Your Name\n\n"
            "GPL-3.0-only. Provided as is, without warranty of any kind.\n\n"
            "Source: github.com/you/flat\n\n"
            "Cupertino Icons by Vladimir Kharlampidi. Source: github.com/flutter/packages, "
            "CupertinoIcons.ttf. Used for the glyphs of the artwork. MIT.\n\n"
            "Inter by The Inter Project Authors. Source: github.com/rsms/inter, Inter Medium. "
            "Used for the dial numerals and the Language preview's greetings, as images of "
            "the text. OFL-1.1.\n\n"
            "The licence texts are on the Licence page.\n",
        )
        package, icons, font = licence.decode().split(f"\n\n{RULE}\n")
        heading = f"{GPL3_TITLE}\n\nFlat\nCopyright (C) 2026 Your Name\n\n"
        self.assertTrue(package.startswith(heading))
        self.assertEqual(
            package.removeprefix(heading).replace(
                "\fGNU General Public License v3.0 (continued)\n\n", "\n\n"
            ),
            GPL3_BODY.rstrip("\n"),
        )
        self.assertEqual(
            icons,
            "MIT License\n\nCupertino Icons\n"
            "Copyright (C) 2016 Vladimir Kharlampidi\n\n" + MIT_BODY,
        )
        self.assertEqual(
            font,
            "SIL Open Font License 1.1\n\nInter\n\n"
            + credits.convert(INTER).strip("\n")
            + "\n",
        )

    def test_2048_as_an_eapp_with_the_runtime(self):
        with Folder(GAME) as path:
            notice, licence, moved = eapp(path, extra_parts=[RUNTIME], move_texts=True)
        self.assertEqual(moved, {})
        self.assertEqual(
            notice.decode(),
            "Copyright (C) 2026 Your Name\n\n"
            "GPL-3.0-only. Provided as is, without warranty of any kind.\n\n"
            "Source: github.com/RepriseOS/homebrew\n\n"
            "Rockbox 2048 by Franklin Wei. Source: github.com/Rockbox/rockbox, "
            "apps/plugins/2048.c and apps/plugins/bitmaps/native/_2048_tiles.48x48x24.bmp. "
            "Used for the game, the tile artwork and the icon cut from it. "
            "GPL-2.0-or-later, used here under GPL-3.0-only. "
            "Rockbox's 2048 is a clone of 2048 by Gabriele Cirulli.\n\n"
            "Rockbox high score table by Linus Nielsen Feltzing. "
            "Source: github.com/Rockbox/rockbox, apps/plugins/lib/highscore.c. "
            "Used for the high score table. GPL-2.0-or-later, used here under GPL-3.0-only.\n\n"
            "eApp SDK runtime by RepriseOS contributors. "
            "Source: github.com/RepriseOS/eapp-sdk, runtime/. "
            "Used for the runtime every eApp links. MIT.\n\n"
            "The licence texts are on the Licence page.\n",
        )
        package, runtime = licence.decode().split(f"\n\n{RULE}\n")
        self.assertTrue(
            package.startswith(
                f"{GPL3_TITLE}\n\n2048\n"
                "Copyright (C) 2026 Your Name\n\n"
                "Rockbox 2048\nCopyright (C) 2014 Franklin Wei\n\n"
                "Rockbox high score table\nCopyright (C) 2005 Linus Nielsen Feltzing\n\n"
                "Copyright (C) 2007 Free Software Foundation"
            )
        )
        self.assertEqual(
            runtime,
            "MIT License\n\neApp SDK runtime\n"
            "Copyright (C) 2026 RepriseOS contributors\n\n" + MIT_BODY + "\n",
        )

    def test_a_name_that_is_no_string_is_reported_before_the_runtime(self):
        listed = GAME + "\n[[part]]\nname = ['x']\nlicense = 'MIT'\n"
        with (
            Folder(listed) as path,
            self.assertRaisesRegex(credits.CreditsError, r'part 3: add name = "..."$'),
        ):
            eapp(path, extra_parts=[RUNTIME])

    def test_the_runtime_is_the_packers(self):
        listed = (
            GAME
            + '\n[[part]]\nname = "eApp SDK runtime"\nlicense = "MIT"\ncopyright = ["x"]\n'
        )
        with (
            Folder(listed) as path,
            self.assertRaisesRegex(
                credits.CreditsError,
                rf'^{path}: part "eApp SDK runtime": the packer adds this part$',
            ),
        ):
            eapp(path, extra_parts=[RUNTIME])


class MessageTests(unittest.TestCase):
    """The spec's validation messages."""

    def error(self, text, files=None, render=extension):
        with Folder(text, files) as path:
            with self.assertRaises(credits.CreditsError) as caught:
                render(path)
            return str(caught.exception).replace(str(path.parent) + "/", "")

    def test_no_bundled_text(self):
        text = FLAT.replace('license_file = "LICENSE.inter"\n', "")
        text = text.replace("OFL-1.1", "OFL-1.0")
        self.assertEqual(
            self.error(text, render=eapp),
            'credits.toml:18: part "Inter": OFL-1.0 has no bundled text; '
            'add license_file = "path/to/the licence file"',
        )

    def test_copyright_lines_needed(self):
        text = FLAT.replace('copyright = ["2016 Vladimir Kharlampidi"]\n', "")
        self.assertEqual(
            self.error(text, {"LICENSE.inter": INTER}, render=eapp),
            'credits.toml:10: part "Cupertino Icons": MIT needs the holder\'s copyright line; '
            'add copyright = ["YEAR HOLDER"]',
        )

    def test_which_licences_need_copyright_lines(self):
        def part(spdx):
            return PACKAGE + f'[[part]]\nname = "p"\nlicense = "{spdx}"\n'

        for spdx in (
            "MIT",
            "BSD-2-Clause",
            "BSD-3-Clause",
            "Zlib",
            "OFL-1.1",
            "Apache-2.0",
        ):
            with self.subTest(spdx):
                self.assertEqual(
                    self.error(part(spdx)),
                    f'credits.toml:5: part "p": {spdx} needs the holder\'s copyright line; '
                    'add copyright = ["YEAR HOLDER"]',
                )
        # A licence file without copyright lines is not enough, for a licence
        # without a bundled text and for every LicenseRef.
        for spdx in ("ISC", "BSD-4-Clause", "OFL-1.0", "LicenseRef-Mine"):
            with self.subTest(spdx):
                self.assertEqual(
                    self.error(
                        part(spdx) + 'license_file = "L"\n',
                        {"L": "Permission to use.\n"},
                    ),
                    f'credits.toml:5: part "p": {credits.shown(spdx)} needs the holder\'s '
                    'copyright line; add copyright = ["YEAR HOLDER"]',
                )
        # Copyright lines in the licence file are enough.
        with Folder(
            part("OFL-1.1") + 'license_file = "L"\n',
            {"L": "Copyright 2020 A\n\nPermission to use.\n"},
        ) as path:
            extension(path)
        # Licences with no notice condition may leave copyright out: a section
        # of its own shows the name alone.
        for spdx in (
            "LGPL-2.1-only",
            "MPL-2.0",
            "CC-BY-4.0",
            "CC0-1.0",
            "0BSD",
        ):
            with self.subTest(spdx):
                with Folder(part(spdx)) as path:
                    _, licence, _ = extension(path)
                self.assertIn("\n\np\n\n", "\n\n" + licence.decode())
        # The package's own copyright stays required.
        self.assertEqual(
            self.error('[package]\nlicense = "GPL-3.0-only"\n'),
            'credits.toml:1: package: add copyright = ["YEAR HOLDER"]',
        )

    def test_a_part_without_copyright_on_the_packages_text(self):
        def pages(extra):
            text = PACKAGE + (
                '[[part]]\nname = "p"\nby = "A"\nlicense = "GPL-2.0-or-later"\n'
            )
            with Folder(text + extra) as path:
                notice, licence, _ = extension(path)
            return notice.decode(), licence.decode()

        header = f"{GPL3_TITLE}\n\nCrossfeed\nCopyright (C) 2026 Me\n\n"
        body = GPL3_BODY.partition("\n\n")[0]
        credit = "p by A. GPL-2.0-or-later, used here under GPL-3.0-only."
        # The Notice page alone names it.
        notice, licence = pages("")
        self.assertIn(credit, notice)
        self.assertTrue(licence.startswith(header + body))
        # With a copyright line both pages do.
        notice, licence = pages('copyright = ["2006 A"]\n')
        self.assertIn(credit, notice)
        self.assertTrue(
            licence.startswith(f"{header}p\nCopyright (C) 2006 A\n\n{body}")
        )

    def test_a_part_whose_copyright_is_in_the_packages_file_keeps_its_name(self):
        text = PACKAGE + 'license = "MIT"\nlicense_file = "L"\n'
        text += '[[part]]\nname = "p"\nlicense = "MIT"\nlicense_file = "L"\n'
        text += 'copyright = ["2020 A"]\n'
        files = {"L": "MIT License\n\nCopyright (c) 2020 A\n\nPermission.\n"}
        with Folder(text, files) as path:
            _, licence, _ = eapp(path)
        self.assertIn("\n\np\n\n", licence.decode())

    def test_extensions_are_gpl3(self):
        self.assertEqual(
            self.error('[package]\ncopyright = ["2026 Me"]\nlicense = "MIT"\n'),
            'credits.toml:3: package: extensions are GPL-3.0-only; remove license = "MIT"',
        )

    def test_unknown_key(self):
        text = (
            PACKAGE
            + '\n[[part]]\nname = "x"\nby = "y"\nsource = "z"\nlicence = "MIT"\n'
        )
        self.assertEqual(
            self.error(text),
            'credits.toml:8: unknown key "licence"; did you mean "license"?',
        )
        self.assertEqual(
            self.error(PACKAGE + 'notise = "x"\n'),
            'credits.toml:3: unknown key "notise"; did you mean "notice"?',
        )
        self.assertEqual(
            self.error("parts = []\n" + PACKAGE),
            'credits.toml:1: unknown key "parts"; did you mean "part"?',
        )

    def part(self, **keys):
        lines = [PACKAGE.rstrip("\n"), "[[part]]", 'name = "x"']
        lines += [f"{k} = {v!r}".replace("'", '"') for k, v in keys.items()]
        return "\n".join(lines) + "\n"

    def test_or_and_and(self):
        self.assertEqual(
            self.error(self.part(copyright=["c"], license="MIT OR Apache-2.0")),
            'credits.toml:6: part "x": "MIT OR Apache-2.0": write the licence you use, '
            'e.g. license = "MIT"',
        )
        self.assertEqual(
            self.error(self.part(copyright=["c"], license="MIT AND Zlib")),
            'credits.toml:6: part "x": "MIT AND Zlib": make one part per licence',
        )
        self.assertIn(
            "write the licence you use",
            self.error(self.part(copyright=["c"], license="(MIT OR Zlib)")),
        )

    def test_operators_in_capitals(self):
        for value, fixed in (
            ("(MIT or Zlib)", "(MIT OR Zlib)"),
            ("MIT and Zlib", "MIT AND Zlib"),
            (
                "GPL-2.0-or-later with Classpath-exception-2.0",
                "GPL-2.0-or-later WITH Classpath-exception-2.0",
            ),
        ):
            with self.subTest(value):
                self.assertEqual(
                    self.error(self.part(copyright=["c"], license=value)),
                    f'credits.toml:6: part "x": "{value}": write the operator in capitals, '
                    f'"{fixed}"',
                )

    def test_with_takes_an_spdx_id(self):
        self.assertEqual(
            self.error(
                self.part(
                    copyright=["c"], license="LicenseRef-Foo WITH GCC-exception-3.1"
                )
            ),
            'credits.toml:6: part "x": "LicenseRef-Foo WITH GCC-exception-3.1": WITH takes an '
            'SPDX id, not a LicenseRef; write license = "LicenseRef-Foo" and put the exception '
            "in its license_file",
        )

    def test_not_an_spdx_id(self):
        for value, guess in (
            ("GPL3", "GPL-3.0-only"),
            ("GPLv2+", "GPL-2.0-or-later"),
            ("GPL-3.0", "GPL-3.0-only"),
            ("LGPL-2.1+", "LGPL-2.1-or-later"),
            ("mit", "MIT"),
            ("Apache-2", "Apache-2.0"),
            ("GPL-2.0 or later", "GPL-2.0-or-later"),
        ):
            with self.subTest(value):
                self.assertEqual(
                    self.error(self.part(license=value, copyright=["c"])),
                    f'credits.toml:5: part "x": "{value}" is not an SPDX id; '
                    f'did you mean "{guess}"?',
                )
        self.assertEqual(
            self.error(self.part(license="Mine", copyright=["c"])),
            'credits.toml:5: part "x": "Mine" is not an SPDX id',
        )
        self.assertEqual(
            self.error(
                self.part(
                    license="GPL-2.0-or-later WITH Classpath-2.0", copyright=["c"]
                )
            ),
            'credits.toml:5: part "x": "Classpath-2.0" is not an SPDX exception; '
            'did you mean "Classpath-exception-2.0"?',
        )

    def test_used_for(self):
        self.assertEqual(
            self.error(
                self.part(used_for="Used for the icons", license="MIT", copyright=["c"])
            ),
            'credits.toml:5: part "x": used_for "Used for the icons": leave out "Used for"',
        )

    def test_a_character_outside_the_font(self):
        text = self.part(license="MIT", license_file="LICENSE.libopus")
        upstream = "Copyright 2001 Xiph.Org\n\nRedistribution in source‐form.\n"
        self.assertEqual(
            self.error(text, {"LICENSE.libopus": upstream}),
            'LICENSE.libopus:3: character U+2010 is not in the system font; use "-"',
        )
        self.assertEqual(
            self.error(self.part(license="MIT", copyright=["2026 中"])),
            'credits.toml:6: part "x": character U+4E2D is not in the system font',
        )
        self.assertEqual(
            self.error(PACKAGE + 'notice_file = "NOTES"\n', {"NOTES": b"\xff"}),
            "NOTES: not UTF-8 (invalid start byte at byte 0)",
        )

    def test_licence_page_overflow(self):
        big = "\n\n".join(f"Term {i}: " + "word " * 100 for i in range(300))
        text = self.part(license="LicenseRef-Big", license_file="BIG", copyright=["c"])
        self.assertRegex(
            self.error(text, {"BIG": big}),
            r"^Licence page: \d+,\d{3} bytes, at most 147,456: remove a part or split the package$",
        )

    def test_a_paragraph_larger_than_a_part(self):
        # An upstream file without blank lines is one paragraph.
        text = self.part(license="LicenseRef-Big", license_file="BIG", copyright=["c"])
        self.assertRegex(
            self.error(text, {"BIG": "word\n" * 6000}),
            r"^Licence page: a paragraph of Big is 30,\d{3} bytes, at most 24,000: "
            r"add blank lines to its licence file, or remove the part$",
        )

    def test_notice_page_overflow(self):
        text = PACKAGE + 'notice = "' + "word " * 1800 + '"\n'
        self.assertRegex(
            self.error(text),
            r"^Notice page: 9,\d\d\d bytes, at most 8,192: "
            r"shorten the package notice or a part's notice$",
        )

    def test_other_checks(self):
        cases = {
            "": 'credits.toml: add a [package] table with copyright = ["YEAR HOLDER"]',
            "[package]\n": 'credits.toml:1: package: add copyright = ["YEAR HOLDER"]',
            '[package]\ncopyright = "2026 Me"\n': (
                "credits.toml:2: package: copyright is a list of lines, "
                'e.g. copyright = ["YEAR HOLDER"]'
            ),
            PACKAGE + 'notice = "a"\nnotice_file = "b"\n': (
                "credits.toml:4: package: notice and notice_file exclude each other; keep one"
            ),
            PACKAGE
            + "[[part]]\nlicense = 'MIT'\n": 'credits.toml:3: part 1: add name = "..."',
            PACKAGE
            + "[[part]]\nname = 'x'\n": 'credits.toml:3: part "x": add license = "SPDX id"',
            self.part(license="MIT", license_file="GONE"): (
                'credits.toml:6: part "x": license_file "GONE": no such file'
            ),
            self.part(license="MIT", copyright=["a"], by="two\nlines"): (
                'credits.toml:7: part "x": by is one line'
            ),
            self.part(license="MIT", copyright=["c"])
            + '[[part]]\nname = "x"\nlicense = "MIT"\n': (
                'credits.toml:8: part "x": another part has this name'
            ),
            PACKAGE + "notice = \n": "credits.toml:3: Invalid value",
            PACKAGE
            + "[[part]]\nname = ['x']\n": 'credits.toml:4: part 1: add name = "..."',
            self.part(license="MIT", copyright=["c"]).replace('"x"', '"Crossfeed"'): (
                'credits.toml:4: part "Crossfeed": a part has the package\'s name'
            ),
        }
        for text, message in cases.items():
            with self.subTest(message):
                self.assertEqual(self.error(text), message)
        self.assertEqual(
            self.error(PACKAGE, render=eapp),
            'credits.toml:1: package: add license = "SPDX id"',
        )


class RuleTests(unittest.TestCase):
    def pages(self, text, files=None, render=eapp, **options):
        with Folder(text, files) as path:
            notice, licence, moved = render(path, **options)
        return notice.decode(), licence.decode(), moved

    def test_copyright_prefixes(self):
        text = (
            '[package]\nlicense = "MIT"\ncopyright = ["2026 Me", "Copyright 2025 You", '
            '"(c) 2024 Them", "© 2023 Us", "  2022   Spaced  "]\n'
        )
        notice, licence, _ = self.pages(text)
        self.assertIn(
            "Copyright (C) 2026 Me\nCopyright 2025 You\n(c) 2024 Them\n(C) 2023 Us\n"
            "Copyright (C) 2022 Spaced\n\nMIT.",
            notice,
        )
        self.assertTrue(
            licence.startswith("MIT License\n\n2048\nCopyright (C) 2026 Me\n")
        )

    def test_lines_in_the_licence_file_are_not_repeated(self):
        text = PACKAGE.replace("[package]", '[package]\nlicense = "MIT"') + (
            '[[part]]\nname = "a"\nlicense = "BSD-3-Clause"\nlicense_file = "L"\n'
            'copyright = ["2001 Ann", "2002 Bob"]\n'
            '[[part]]\nname = "b"\nlicense = "BSD-3-Clause"\nlicense_file = "L"\n'
        )
        upstream = "Copyright (c) 2001 Ann.\n\nRedistribution is permitted.\n"
        _, licence, _ = self.pages(text, {"L": upstream})
        self.assertIn(
            'BSD 3-Clause "New" or "Revised" License\n\na\nCopyright (C) 2002 Bob\n\nb\n\n'
            "Copyright (c) 2001 Ann.\n\nRedistribution is permitted.\n",
            licence,
        )
        self.assertEqual(licence.count("Redistribution is permitted."), 1)

    def test_copyright_lines_match_without_their_marks(self):
        for line in (
            "Copyright (c) 2020 A. All rights reserved.",
            "© 2020 A",
            "(C) 2020 A, all rights reserved",
            "COPYRIGHT 2020 A.",
        ):
            with self.subTest(line):
                text = PACKAGE.replace("[package]", '[package]\nlicense = "MIT"') + (
                    '[[part]]\nname = "a"\nlicense = "BSD-3-Clause"\nlicense_file = "L"\n'
                    'copyright = ["2020 A"]\n'
                )
                _, licence, _ = self.pages(text, {"L": f"{line}\n\nRedistribution.\n"})
                self.assertIn("\n\na\n\n", licence)
                self.assertNotIn("Copyright (C) 2020 A\n", licence)
        self.assertEqual(
            credits.holder("Copyright (c) 2020 A. All rights reserved."),
            credits.holder(credits.copyright_line("2020 A")),
        )
        # A file with only a © line needs no copyright key.
        text = PACKAGE.replace("[package]", '[package]\nlicense = "MIT"') + (
            '[[part]]\nname = "a"\nlicense = "MIT"\nlicense_file = "L"\n'
        )
        self.pages(text, {"L": "© 2020 A\n\nTerms.\n"})

    def test_the_sharing_table(self):
        def sections(package, *licences):
            text = f'[package]\ncopyright = ["c"]\nlicense = "{package}"\n'
            for i, spdx in enumerate(licences):
                text += (
                    f'[[part]]\nname = "p{i}"\nlicense = "{spdx}"\ncopyright = ["c"]\n'
                )
            notice, licence, _ = self.pages(text, render=eapp, move_texts=True)
            # Each part's licence as its Notice paragraph names it.
            index = [
                p.replace(". ", ": ", 1).rstrip(".")
                for p in notice.split("\n\n")
                if p.startswith("p")
            ]
            page = "\n\n" + licence.replace(credits.PART_BREAK, "\n\n")
            found = {
                name: page.find(f"\n{title(text)}\n\n")
                for text, name in credits.TEXT_NAMES.items()
            }
            headings = sorted((n for n, at in found.items() if at >= 0), key=found.get)
            return index, headings

        index, headings = sections(
            "GPL-3.0-only", "GPL-2.0-or-later", "GPL-3.0-or-later"
        )
        self.assertEqual(
            index,
            [
                "p0: GPL-2.0-or-later, used here under GPL-3.0-only",
                "p1: GPL-3.0-or-later, used here under GPL-3.0-only",
            ],
        )
        self.assertEqual(headings, ["GNU General Public License v3.0"])
        index, headings = sections("GPL-2.0-only", "GPL-2.0-or-later")
        self.assertEqual(index, ["p0: GPL-2.0-or-later, used here under GPL-2.0-only"])
        self.assertEqual(headings, ["GNU General Public License v2.0"])
        # With an MIT package a GPL-2.0-or-later part shares a GPL-3.0 part's text.
        index, headings = sections("MIT", "GPL-3.0-only", "GPL-2.0-or-later")
        self.assertEqual(index[1], "p1: GPL-2.0-or-later, used here under GPL-3.0-only")
        self.assertEqual(headings, ["MIT License", "GNU General Public License v3.0"])
        # The package shows its own text: a GPL-2.0-or-later package keeps
        # GPL-2.0 beside a GPL-3.0-only part.
        index, headings = sections("GPL-2.0-or-later", "GPL-3.0-only")
        self.assertEqual(index, ["p0: GPL-3.0-only"])
        self.assertEqual(
            headings,
            ["GNU General Public License v2.0", "GNU General Public License v3.0"],
        )
        index, headings = sections("LGPL-3.0-only", "LGPL-2.1-or-later")
        self.assertEqual(
            index, ["p0: LGPL-2.1-or-later, used here under LGPL-3.0-only"]
        )
        # Nothing else is shared: GPL-2.0-only keeps its own text.
        index, headings = sections("GPL-3.0-only", "GPL-2.0-only", "MIT", "Apache-2.0")
        self.assertEqual(index, ["p0: GPL-2.0-only", "p1: MIT", "p2: Apache-2.0"])
        # The package comes first. The dependencies follow in size order.
        self.assertEqual(
            headings,
            [
                "GNU General Public License v3.0",
                "MIT License",
                "Apache License 2.0",
                "GNU General Public License v2.0",
            ],
        )

    def test_lgpl2_or_later_shares_an_lgpl21_text(self):
        text = '[package]\ncopyright = ["c"]\nlicense = "MIT"\n'
        text += '[[part]]\nname = "a"\nlicense = "LGPL-2.1-or-later"\n'
        text += '[[part]]\nname = "b"\nlicense = "LGPL-2.0-or-later"\n'
        notice, licence, _ = self.pages(text, move_texts=True)
        self.assertIn(
            "b. LGPL-2.0-or-later, used here under LGPL-2.1-or-later.", notice
        )
        # One section under the LGPL-2.1 text's title.
        self.assertIn(f"\n{title('lgpl-2.1')}\n\na\n\nb\n\n", licence)
        self.assertEqual(licence.count("GNU Library General Public License"), 0)
        # Without an LGPL-2.1 text it needs its own file.
        text = PACKAGE + '[[part]]\nname = "b"\nlicense = "LGPL-2.0-or-later"\n'
        with Folder(text) as path, self.assertRaises(credits.CreditsError):
            extension(path)

    def test_a_shared_text_heading_names_the_licences_of_its_parts(self):
        # libopus's file holds its BSD-2-Clause and its BSD-3-Clause text.
        text = PACKAGE + (
            '[[part]]\nname = "libopus"\nlicense = "BSD-2-Clause"\nlicense_file = "L"\n'
            '[[part]]\nname = "libopus SILK"\nlicense = "BSD-3-Clause"\nlicense_file = "L"\n'
            '[[part]]\nname = "more"\nlicense = "BSD-2-Clause"\nlicense_file = "L"\n'
        )
        heading = (
            'BSD 2-Clause "Simplified" License and '
            'BSD 3-Clause "New" or "Revised" License'
        )
        upstream = "Copyright (c) 2001 A\n\nRedistribution is permitted.\n"
        _, licence, _ = self.pages(text, {"L": upstream}, render=extension)
        self.assertIn(
            f"{heading}\n\nlibopus\n\nlibopus SILK\n\nmore\n\nCopyright (c) 2001 A\n\n",
            licence,
        )
        # The "(continued)" line names both.
        _, licence, _ = self.pages(
            text, {"L": "Copyright (c) 2001 A\n\n" + long_text(90)}, render=extension
        )
        self.assertIn(f"\f{heading} (continued)\n\n", licence)
        # Three licences: "A, B and C".
        self.assertEqual(credits.joined(["A", "B", "C"]), "A, B and C")
        # A titled file keeps its title: FFmpeg's LGPL-2.1 COPYING under
        # LGPL-2.1-or-later and LGPL-2.0-or-later parts.
        text = PACKAGE + (
            '[[part]]\nname = "a"\nlicense = "LGPL-2.1-or-later"\nlicense_file = "C"\n'
            '[[part]]\nname = "b"\nlicense = "LGPL-2.0-or-later"\nlicense_file = "C"\n'
        )
        copying = (
            "GNU LESSER GENERAL PUBLIC LICENSE\nVersion 2.1, February 1999\n\n"
            + long_text(90)
        )
        _, licence, _ = self.pages(text, {"C": copying}, render=extension)
        self.assertIn(
            "GNU LESSER GENERAL PUBLIC LICENSE Version 2.1, February 1999\n\na\n\nb\n\n",
            licence,
        )
        self.assertIn(
            "\fGNU Lesser General Public License v2.1 (continued)\n\n", licence
        )
        self.assertNotIn("Library General Public License", licence)
        # The order of the parts does not change the section.
        reversed_ = PACKAGE + (
            '[[part]]\nname = "b"\nlicense = "LGPL-2.0-or-later"\nlicense_file = "C"\n'
            '[[part]]\nname = "a"\nlicense = "LGPL-2.1-or-later"\nlicense_file = "C"\n'
        )
        _, again, _ = self.pages(reversed_, {"C": copying}, render=extension)
        self.assertEqual(again, licence.replace("\n\na\n\nb\n\n", "\n\nb\n\na\n\n"))

    def test_a_shared_bundled_text_keeps_its_licences_heading(self):
        # A GPL-2.0-or-later part on the GPL-3.0 text adds no GPL-2.0 name.
        with Folder(CROSSFEED) as path:
            found = credits.sections(
                credits.load(path, fixed_license="GPL-3.0-only"), "Crossfeed"
            )
        self.assertEqual(
            [s.headings for s in found], [["GNU General Public License v3.0"]]
        )
        self.assertEqual(found[0].heading, "GNU General Public License v3.0")

    def test_lgpl3_brings_gpl3(self):
        text = '[package]\ncopyright = ["c"]\nlicense = "MIT"\n[[part]]\nname = "lib"\n'
        text += 'license = "LGPL-3.0-only"\ncopyright = ["2020 Lib"]\n'
        _, licence, _ = self.pages(text, move_texts=True)
        page = licence.replace(credits.PART_BREAK, "\n\n")
        self.assertTrue(page.startswith("MIT License\n\n"))
        order = [
            page.index(h)
            for h in (
                "MIT License\n\n",
                f"\n{title('lgpl-3.0')}\n\nlib\n",
                f"\n{GPL3_TITLE}\n\nCopyright (C) 2007",
            )
        ]
        self.assertEqual(order, sorted(order))

    def test_license_ref_and_with(self):
        text = PACKAGE.replace(
            "[package]", '[package]\nlicense = "LicenseRef-Mine"\nlicense_file = "L"'
        )
        text += '[[part]]\nname = "gcc"\nlicense = "GPL-3.0-or-later WITH GCC-exception-3.1"\n'
        text += 'license_file = "G"\ncopyright = ["2009 FSF"]\n'
        notice, licence, _ = self.pages(
            text, {"L": "Use it.\n", "G": "The runtime exception.\n"}
        )
        self.assertIn("Mine. Provided as is", notice)
        self.assertIn("GPL-3.0-or-later WITH GCC-exception-3.1.", notice)
        self.assertEqual(
            licence,
            "Mine\n\n2048\nCopyright (C) 2026 Me\n\nUse it.\n\n"
            f"{RULE}\nGNU General Public License v3.0 with GCC-exception-3.1\n\ngcc\n"
            "Copyright (C) 2009 FSF\n\nThe runtime exception.\n",
        )
        no_file = (
            PACKAGE
            + '[[part]]\nname = "gcc"\nlicense = "GPL-3.0-or-later WITH GCC-exception-3.1"\n'
        )
        with (
            Folder(no_file + 'copyright = ["c"]\n') as path,
            self.assertRaisesRegex(
                credits.CreditsError, "WITH GCC-exception-3.1 has no bundled text"
            ),
        ):
            extension(path)

    def test_notice_files_and_credit(self):
        text = PACKAGE.replace(
            "[package]", '[package]\nlicense = "MIT"\nnotice_file = "NOTES"'
        )
        text += '[[part]]\nname = "lib"\ncredit = "The lib, by its authors"\nby = "ignored"\n'
        text += 'license = "Apache-2.0"\ncopyright = ["2019 Lib"]\nnotice_file = "NOTICE.lib"\n'
        text += '[[part]]\nname = "tool"\nlicense = "MIT"\ncopyright = ["2020 T"]\n'
        text += 'notice = "Changed."\n'
        notice, licence, _ = self.pages(
            text,
            {
                "NOTES": "First\r\nline.\r\n\r\n\r\nSecond.\n",
                "NOTICE.lib": "Lib\nThis product includes\nlib.\n\nPortions by others.\n",
            },
        )
        # A part's notice_file continues its paragraph, reflowed; its further
        # paragraphs follow.
        self.assertIn(
            "MIT. Provided as is, without warranty of any kind.\n\nSource: "
            "github.com/RepriseOS/homebrew\n\nFirst line.\n\nSecond.\n\n"
            "The lib, by its authors. Apache-2.0. Lib This product includes lib.\n\n"
            "Portions by others.\n\n"
            "tool. MIT. Changed.\n\nThe licence texts are on the Licence page.\n",
            notice,
        )
        self.assertNotIn("This product includes", licence)
        self.assertIn(
            f"{RULE}\n{title('apache-2.0')}\n\nlib\nCopyright (C) 2019 Lib\n\n"
            "TERMS AND CONDITIONS",
            licence,
        )

    def test_notices_are_reflowed(self):
        text = PACKAGE.replace(
            "[package]",
            '[package]\nlicense = "MIT"\nnotice = """\nOne\nparagraph.\n\nTwo.\n"""',
        )
        text += '[[part]]\nname = "a"\nlicense = "MIT"\ncopyright = ["c"]\n'
        text += 'notice = """\nChanged\nby us.\n\nMore.\n"""\n'
        text += '[[part]]\nname = "b"\nlicense = "MIT"\ncopyright = ["c"]\nnotice = "Short."\n'
        notice, _, _ = self.pages(text)
        self.assertIn(
            "homebrew\n\nOne paragraph.\n\nTwo.\n\n"
            "a. MIT. Changed by us.\n\nMore.\n\nb. MIT. Short.\n\n"
            "The licence texts",
            notice,
        )

    def test_a_parts_notice_and_notice_file_exclude_each_other(self):
        text = PACKAGE + '[[part]]\nname = "x"\nlicense = "MIT"\ncopyright = ["c"]\n'
        with Folder(text + 'notice = "a"\nnotice_file = "N"\n', {"N": "b\n"}) as path:
            with self.assertRaises(credits.CreditsError) as caught:
                extension(path)
        self.assertEqual(
            str(caught.exception).replace(str(path.parent) + "/", ""),
            'credits.toml:8: part "x": notice and notice_file exclude each other; keep one',
        )
        with (
            Folder(text + 'notice_file = "GONE"\n') as path,
            self.assertRaisesRegex(
                credits.CreditsError, 'part "x": notice_file "GONE": no such file$'
            ),
        ):
            extension(path)
        with (
            Folder(text + 'notice_file = "N"\n', {"N": "Ok ‐ no.\n"}) as path,
            self.assertRaisesRegex(credits.CreditsError, "N:1: character U\\+2010"),
        ):
            extension(path)

    def test_convert_keeps_a_heading_in_capitals_on_its_own(self):
        self.assertEqual(
            credits.convert("PREAMBLE\nThe goals of the licence\nare these.\n"),
            "PREAMBLE\n\nThe goals of the licence are these.\n",
        )

    def test_titles_of_licence_files(self):
        # A licence file whose first line names the licence has that title;
        # one without, such as libopus's, gets the short name.
        text = '[package]\ncopyright = ["2026 Me"]\nlicense = "GPL-3.0-only"\n'
        text += '[[part]]\nname = "tiny"\nlicense = "MIT"\nlicense_file = "MIT.txt"\n'
        text += '[[part]]\nname = "libopus"\nlicense = "BSD-3-Clause"\nlicense_file = "OPUS"\n'
        mit = "mit  license\n\nCopyright (c) 2020 Tiny\n\nPermission is granted.\n"
        opus = (
            "Copyright 2001-2011 Xiph.Org, Skype Limited, Octasic,\n"
            "Jean-Marc Valin, Timothy B. Terriberry\n\nRedistribution is permitted.\n"
        )
        _, licence, _ = self.pages(text, {"MIT.txt": mit, "OPUS": opus})
        self.assertIn(
            "mit license\n\ntiny\n\nCopyright (c) 2020 Tiny\n\n"
            f"Permission is granted.\n\n{RULE}\n"
            'BSD 3-Clause "New" or "Revised" License\n\nlibopus\n\n'
            "Copyright 2001-2011 Xiph.Org, Skype Limited, Octasic, Jean-Marc Valin, "
            "Timothy B. Terriberry\n\nRedistribution is permitted.\n",
            licence,
        )
        self.assertTrue(licence.startswith(f"{GPL3_TITLE}\n\n2048\n"))

    def test_title_names(self):
        for spdx, first in (
            ("MIT", "The MIT License (MIT)"),
            ("MIT", "MIT License"),
            ("MIT", "the  mit license"),
            ("BSD-3-Clause", "BSD 3-Clause License"),
            ("BSD-3-Clause", 'The BSD 3-Clause "New" or "Revised" License'),
            ("Apache-2.0", "Apache License, Version 2.0"),
            ("Apache-2.0", "Apache License"),
            (
                "Apache-2.0",
                "Apache License\nVersion 2.0, January 2004\nhttp://www.apache.org/licenses/",
            ),
            ("GPL-3.0-or-later", "GNU GENERAL PUBLIC LICENSE\nVersion 3, 29 June 2007"),
            ("GPL-2.0-only", "GNU General Public License, version 2"),
            ("OFL-1.1", "SIL Open Font License 1.1"),
            ("OFL-1.1", "SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007"),
            (
                "GPL-3.0-or-later WITH GCC-exception-3.1",
                "GNU General Public License v3.0",
            ),
        ):
            with self.subTest(first):
                self.assertTrue(credits.file_titled(first, spdx))
        for spdx, first in (
            ("MIT", "Copyright (c) 2016 Vladimir Kharlampidi"),
            ("MIT", "MIT License\nCopyright (c) 2016 Someone"),
            ("BSD-3-Clause", "MIT License"),
            ("MIT", "The MIT License (MIT) " + "x" * 60),
            ("OFL-1.0", "SIL OPEN FONT LICENSE Version 1.0 - 22 November 2005"),
        ):
            with self.subTest(first):
                self.assertFalse(credits.file_titled(first, spdx))

    def test_fonts_share_the_bundled_ofl(self):
        # One text below every font's copyright line, reserved name included.
        text = '[package]\ncopyright = ["2026 Me"]\nlicense = "GPL-3.0-only"\n'
        for name, line in (
            ("Inter", "2020 The Inter Project Authors"),
            ("Orbitron", "2009 Matt McInerney, with Reserved Font Name Orbitron."),
        ):
            text += f'[[part]]\nname = "{name}"\nlicense = "OFL-1.1"\n'
            text += f'copyright = ["{line}"]\n'
        _, licence, _ = self.pages(text)
        self.assertIn(
            f"{RULE}\nSIL OPEN FONT LICENSE Version 1.1 - 26 February 2007\n\n"
            "Inter\nCopyright (C) 2020 The Inter Project Authors\n\n"
            "Orbitron\nCopyright (C) 2009 Matt McInerney, with Reserved Font Name "
            "Orbitron.\n\nPREAMBLE\n\n",
            licence,
        )
        self.assertEqual(licence.count("PREAMBLE\n\nThe goals of the Open Font"), 1)

    def test_a_titled_file_keeps_its_title_once(self):
        # Cupertino Icons' file: its title heads the section, then the name,
        # then the file from its copyright line on.
        text = '[package]\ncopyright = ["2026 Me"]\nlicense = "GPL-3.0-only"\n'
        text += (
            '[[part]]\nname = "Cupertino Icons"\nlicense = "MIT"\nlicense_file = "L"\n'
        )
        text += 'copyright = ["2016 Vladimir Kharlampidi"]\n'
        upstream = (
            "The MIT License (MIT)\n\nCopyright (c) 2016 Vladimir Kharlampidi\n\n"
            "Permission is hereby granted.\n"
        )
        _, licence, _ = self.pages(text, {"L": upstream})
        self.assertTrue(
            licence.startswith(f"{GPL3_TITLE}\n\n2048\nCopyright (C) 2026 Me\n\n")
        )
        self.assertTrue(
            licence.endswith(
                f"\n\n{RULE}\nThe MIT License (MIT)\n\nCupertino Icons\n\n"
                "Copyright (c) 2016 Vladimir Kharlampidi\n\nPermission is hereby granted.\n"
            )
        )
        self.assertEqual(licence.count("The MIT License"), 1)

    def test_the_rule(self):
        self.assertEqual(RULE, "\u2013" * 43)
        self.assertEqual(credits.undrawable(RULE), "")

    def test_files(self):
        text = (
            PACKAGE + 'notice_file = "N"\n[[part]]\nname = "a"\nlicense_file = "x/L"\n'
        )
        text += 'notice_file = "N"\n'
        with Folder(text) as path:
            self.assertEqual(credits.files(path), ["N", "x/L"])
            path.write_text("[package")
            self.assertEqual(credits.files(path), [])


def title(name):
    """The heading of a bundled text's section."""
    return (
        credits.bundled(name).partition("\n\n")[0]
        if name in credits.TITLED
        else credits.TEXT_NAMES[name]
    )


def long_text(paragraphs, size=300):
    return "\n\n".join(f"Clause {i}. " + "x" * size for i in range(paragraphs)) + "\n"


class CutTests(unittest.TestCase):
    def test_parts_break_between_paragraphs_and_keep_header_blocks(self):
        # The package's text nearly fills a part; the GPL section's header
        # block and first paragraph go to the next part whole.
        text = PACKAGE.replace(
            "[package]", '[package]\nlicense = "LicenseRef-Own"\nlicense_file = "L"'
        )
        names = "".join(
            f'[[part]]\nname = "part {i}"\nlicense = "GPL-3.0-only"\ncopyright = ["{i} Holder"]\n'
            for i in range(30)
        )
        with Folder(text + names, {"L": long_text(74)}) as path:
            _, licence, _ = eapp(path)
        parts = licence.decode().split(credits.PART_BREAK)
        self.assertEqual(len(parts), 3)
        for part in parts:
            self.assertLessEqual(len(part.encode()), credits.PART_BYTES)
            self.assertFalse(part.startswith("\n") or part.endswith("\n\n"))
        # The reader takes a part whole when it ends at a form feed or at the
        # page's end within PART_BYTES.
        self.assertTrue(parts[-1].endswith("\n"))
        # A rule only between sections in one part.
        self.assertTrue(parts[0].startswith("Own\n\n2048\n"))
        self.assertFalse(parts[0].endswith(RULE))
        self.assertTrue(parts[1].startswith(f"{GPL3_TITLE}\n\npart 0\n"))
        self.assertIn(
            "part 29\nCopyright (C) 29 Holder\n\nCopyright (C) 2007 Free", parts[1]
        )
        self.assertTrue(
            parts[2].startswith("GNU General Public License v3.0 (continued)\n\n")
        )
        self.assertNotIn(RULE, parts[1] + parts[2])
        # Every paragraph of the texts is there once, whole.
        joined = "\n\n".join(parts)
        for paragraph in GPL3.split("\n\n") + long_text(74).strip().split("\n\n"):
            self.assertIn(paragraph, joined)
        # A section that starts in one part goes on in the next with its
        # heading; that part starts with no rule.
        with Folder(text + names, {"L": long_text(10)}) as path:
            _, licence, _ = eapp(path)
        parts = licence.decode().split(credits.PART_BREAK)
        self.assertIn(
            f"Clause 9. {'x' * 300}\n\n{RULE}\n{GPL3_TITLE}\n\npart 0\n", parts[0]
        )
        self.assertTrue(
            parts[1].startswith("GNU General Public License v3.0 (continued)\n\n")
        )

    def test_the_last_part_counts_the_line_end(self):
        section = types.SimpleNamespace(heading="H")
        units = [
            (section, ["a" * 100], False, True),
            (section, ["b" * (credits.PART_BYTES - 102)], True, False),
        ]
        # 100 + 2 + 23,898 bytes fill a part; the line end does not fit.
        parts = credits._paginate(units)
        self.assertEqual(len(parts), 2)
        self.assertEqual(parts[1][0], "H (continued)")
        units[1] = (section, ["b" * (credits.PART_BYTES - 103)], True, False)
        self.assertEqual(len(credits._paginate(units)), 1)

    def test_a_paragraph_that_fills_a_part_leaves_out_the_heading(self):
        section = types.SimpleNamespace(heading="Long Licence")
        units = [
            (section, ["a" * 100], False, True),
            (section, ["b" * (credits.PART_BYTES - 10)], True, False),
        ]
        parts = credits._paginate(units)
        self.assertEqual(len(parts), 2)
        self.assertEqual(parts[1], ["b" * (credits.PART_BYTES - 10)])

    def test_the_core_cuts_at_the_part_breaks(self):
        with Folder(CROSSFEED) as path:
            _, licence, _ = extension(path)
        self.assertEqual(licence.count(credits.PART_BREAK.encode()), 1)
        self.assertLessEqual(licence.index(b"\f"), credits.PART_BYTES)

    def test_a_short_page_has_one_part(self):
        with Folder(PACKAGE.replace("[package]", '[package]\nlicense = "MIT"')) as path:
            _, licence, _ = eapp(path)
        self.assertNotIn(b"\f", licence)
        self.assertTrue(licence.endswith(b"\n") and not licence.endswith(b"\n\n"))


class OverflowTests(unittest.TestCase):
    def test_an_eapp_moves_the_largest_texts_the_packages_last(self):
        text = PACKAGE.replace("[package]", '[package]\nlicense = "GPL-3.0-only"')
        text += '[[part]]\nname = "newlib"\nlicense = "LicenseRef-newlib"\nlicense_file = "N"\n'
        text += 'copyright = ["1990 Red Hat"]\n'
        text += '[[part]]\nname = "small"\nlicense = "MIT"\ncopyright = ["2020 S"]\n'
        heard = []
        with Folder(text, {"N": long_text(400)}) as path:
            _, licence, moved = eapp(path, move_texts=True, warn=heard.append)
        self.assertEqual(list(moved), ["COPYING.newlib"])
        self.assertTrue(
            moved["COPYING.newlib"].startswith(
                b"newlib\n\nnewlib\nCopyright (C) 1990 Red Hat\n\nClause 0."
            )
        )
        page = licence.decode()
        self.assertIn(
            f"{RULE}\nnewlib\n\nnewlib\nCopyright (C) 1990 Red Hat\n\n"
            "Licence text: COPYING.newlib",
            page,
        )
        self.assertNotIn("Clause 1.", page)
        self.assertIn("GNU GENERAL PUBLIC LICENSE", page)
        self.assertEqual(len(heard), 1)
        self.assertRegex(
            heard[0],
            r"^Licence page: \d+,\d{3} bytes, at most 147,456: newlib's text is "
            r"\d+,\d{3} bytes; written as COPYING.newlib$",
        )

    def test_an_eapp_moves_a_text_with_a_paragraph_larger_than_a_part(self):
        text = PACKAGE.replace("[package]", '[package]\nlicense = "GPL-3.0-only"')
        text += (
            '[[part]]\nname = "blob"\nlicense = "LicenseRef-blob"\nlicense_file = "B"\n'
        )
        text += 'copyright = ["2000 B"]\n'
        heard = []
        with Folder(text, {"B": "word\n" * 6000}) as path:
            _, licence, moved = eapp(path, move_texts=True, warn=heard.append)
        self.assertEqual(list(moved), ["COPYING.blob"])
        self.assertIn("Licence text: COPYING.blob", licence.decode())
        self.assertEqual(len(heard), 1)
        self.assertRegex(
            heard[0],
            r"^Licence page: a paragraph of blob is 30,\d{3} bytes, at most 24,000: "
            r"blob's text is 29,999 bytes; written as COPYING.blob$",
        )

    def test_an_extension_cannot_move_a_text(self):
        text = PACKAGE + '[[part]]\nname = "newlib"\nlicense = "LicenseRef-newlib"\n'
        text += 'license_file = "N"\ncopyright = ["1990 Red Hat"]\n'
        with (
            Folder(text, {"N": long_text(400)}) as path,
            self.assertRaisesRegex(
                credits.CreditsError, "remove a part or split the package$"
            ),
        ):
            extension(path)


class ExtensionTests(unittest.TestCase):
    DOCUMENT = {
        "name": "Crossfeed",
        "repository": "https://github.com/RepriseOS/extensions",
    }

    def test_the_entries_are_notice_and_license(self):
        with Folder(CROSSFEED) as path:
            assets = rvx.text_assets(self.DOCUMENT, path.parent)
            notice, licence, _ = extension(path, extra_parts=[rvx.SDK_PART])
        self.assertEqual([a["name"] for a in assets], ["notice", "license"])
        self.assertIn(b"adapted from the RepriseOS core by lgreitis", notice)
        self.assertEqual([a["data"] for a in assets], [notice, licence])
        for a in assets:
            self.assertEqual(
                (a["kind"], a["preload"], a["compress"]), (rvx.KIND_DATA, "never", True)
            )
        self.assertEqual(
            (manifest.NOTICE_ENTRY, manifest.LICENSE_ENTRY), ("notice", "license")
        )

    def test_credits_toml_is_required(self):
        with (
            tempfile.TemporaryDirectory() as folder,
            self.assertRaisesRegex(
                ValueError,
                "credits.toml: missing; every extension credits its work there",
            ),
        ):
            rvx.text_assets(self.DOCUMENT, folder)


class BundledTextTests(unittest.TestCase):
    def test_every_bundled_id_has_a_text_and_a_heading(self):
        self.assertIn(manifest.LICENSE, credits.BUNDLED)
        for spdx, name in credits.BUNDLED.items():
            with self.subTest(spdx):
                self.assertIn(spdx, credits.NAMES)
                self.assertTrue(credits.bundled(name))
                self.assertIn(name, credits.TEXT_NAMES)
        for spdx, shared in credits.SHARES.items():
            self.assertTrue(set(shared) <= set(credits.BUNDLED))

    def test_shipped_texts_are_reflowed_and_drawable(self):
        for path in sorted(credits.LICENCES.glob("*.txt")):
            text = path.read_text(encoding="utf-8")
            with self.subTest(path.name):
                self.assertEqual(credits.undrawable(text), "")
                self.assertTrue(text.endswith("\n") and not text.endswith("\n\n"))
                self.assertNotIn("\n\n\n", text)
                self.assertNotIn("  ", text)
                self.assertNotIn("Copyright (c) <year>", text)
                longest = max(len(line) for line in text.split("\n"))
                self.assertGreater(longest, 200)
                # Each paragraph fits a part of the Licence page.
                self.assertLess(max(len(p.encode()) for p in text.split("\n\n")), 4000)

    def test_gpl3_is_the_cores_copying(self):
        copying = (TOOLS.parent / "COPYING").read_text()
        self.assertEqual(GPL3 + "\n", credits.convert(copying))


class ConvertTests(unittest.TestCase):
    def test_paragraphs_become_lines_and_titles_keep_theirs(self):
        upstream = (
            "                    GNU GENERAL PUBLIC LICENSE\n"
            "                       Version 3, 29 June 2007\n"
            "\n"
            "  The licenses for most software and other practical works are\n"
            "designed to take away your freedom.  See <https://www.gnu.org/licenses/>.\n"
            "\f\n"
            "1. Definitions\n"
            "--------------\n"
            "\n"
            "************************************************************************\n"
            "*                                                                      *\n"
            "*  6. Disclaimer of Warranty                                           *\n"
            "*  -------------------------                                           *\n"
            "*                                                                      *\n"
            '*  Covered Software is provided under this License on an "as is"       *\n'
            "*  basis.                                                              *\n"
            "************************************************************************\n"
        )
        self.assertEqual(
            credits.convert(upstream),
            "GNU GENERAL PUBLIC LICENSE\nVersion 3, 29 June 2007\n\n"
            "The licenses for most software and other practical works are designed to "
            "take away your freedom. See <https://www.gnu.org/licenses/>.\n\n"
            "1. Definitions\n\n"
            "6. Disclaimer of Warranty\n\n"
            'Covered Software is provided under this License on an "as is" basis.\n',
        )

    def test_tabs_count_eight_and_a_title_keeps_its_lines(self):
        upstream = (
            "\t\t    GNU GENERAL PUBLIC LICENSE\n"
            "\t\t       Version 2, June 1991\n\n"
            "\t\t    GNU GENERAL PUBLIC LICENSE\n"
            "   TERMS AND CONDITIONS FOR COPYING, DISTRIBUTION AND MODIFICATION\n"
        )
        self.assertEqual(
            credits.convert(upstream),
            "GNU GENERAL PUBLIC LICENSE\nVersion 2, June 1991\n\n"
            "GNU GENERAL PUBLIC LICENSE\n"
            "TERMS AND CONDITIONS FOR COPYING, DISTRIBUTION AND MODIFICATION\n",
        )

    def test_the_template_copyright_line_goes(self):
        self.assertEqual(
            credits.convert(
                "MIT License\n\nCopyright (c) <year> <copyright holders>\n\nTerms.\n"
            ),
            "MIT License\n\nTerms.\n",
        )
        self.assertEqual(
            credits.convert("Copyright (C) YEAR by AUTHOR EMAIL\n\nTerms.\n"),
            "Terms.\n",
        )
        # Inside a paragraph, as in the GPL's appendix, it stays.
        self.assertEqual(
            credits.convert("<program>\nCopyright (C) <year>  <name of author>\n"),
            "<program> Copyright (C) <year> <name of author>\n",
        )


class CommandTests(unittest.TestCase):
    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(TOOLS / "credits.py"), *map(str, args)],
            capture_output=True,
            text=True,
        )

    def test_check_and_pages(self):
        with Folder(CROSSFEED) as path:
            self.assertEqual(
                self.run_tool("check", path, "--kind", "extension").returncode, 0
            )
            shown = self.run_tool(
                "pages", path, "--kind", "extension", "--name", "Crossfeed"
            )
            self.assertIn("GPL-3.0-only. Provided as is", shown.stdout)
            # pages needs a kind.
            self.assertNotEqual(self.run_tool("pages", path).returncode, 0)
            # An extension is GPL-3.0-only.
            path.write_text(PACKAGE + 'license = "MIT"\n')
            failed = self.run_tool("check", path, "--kind", "extension")
            self.assertIn("extensions are GPL-3.0-only", failed.stderr)
            self.assertEqual(self.run_tool("check", path).returncode, 0)
            path.write_text(PACKAGE)
            self.assertEqual(
                self.run_tool("check", path, "--kind", "extension").returncode, 0
            )
            path.write_text(PACKAGE + 'license = "GPL3"\n')
            failed = self.run_tool("check", path)
            self.assertEqual(failed.returncode, 1)
            self.assertIn(
                '"GPL3" is not an SPDX id; did you mean "GPL-3.0-only"?', failed.stderr
            )


if __name__ == "__main__":
    unittest.main()
