# SPDX-License-Identifier: GPL-3.0-only
"""The checks of tools/check_tree.py."""

import contextlib
import io
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_tree


class CheckTreeTests(unittest.TestCase):
    def folder(self, files, ceilings):
        """A Git folder holding `files`, checked with `ceilings`."""
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        subprocess.run(["git", "init", "-q", str(root)], check=True)
        for name, text in files.items():
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text(text, encoding="utf-8")
        ceiling = patch.object(check_tree, "CEILINGS", ceilings or {})
        ceiling.start()
        self.addCleanup(ceiling.stop)
        return root

    def check(self, files, ceilings=None):
        """(file, line, fails) of each finding in a folder holding `files`."""
        root = self.folder(files, ceilings)
        return [(name, line, fails) for name, line, _, fails in check_tree.check(root)]

    def test_exit_code(self):
        long, longer = "core/a.c", "core/b.c"
        for files, code in (
            ({long: "\n" * 900}, 0),
            ({long: "\n" * 1001}, 1),
            ({long: "\n" * 1001, longer: "\n" * 900}, 1),
        ):
            with (
                self.subTest(files=list(files)),
                contextlib.redirect_stdout(io.StringIO()),
            ):
                root = self.folder(files, None)
                self.assertEqual(check_tree.main(["--root", str(root)]), code)

    def test_every_source_folder_and_suffix_has_the_limit(self):
        for name in ("core/a.h", "boot/companion/a.S", "usb-helper/a.c"):
            with self.subTest(name=name):
                self.assertEqual(self.check({name: "\n" * 1001}), [(name, 1, True)])

    def test_long_files(self):
        name = "core/runtime/ui/long.c"
        self.assertEqual(self.check({name: "\n" * 800}), [])
        self.assertEqual(self.check({name: "\n" * 801}), [(name, 1, False)])
        self.assertEqual(self.check({name: "\n" * 1000}), [(name, 1, False)])
        self.assertEqual(self.check({name: "\n" * 1001}), [(name, 1, True)])

    def test_tables_the_sdk_and_python_have_no_limit(self):
        for name in ("core/a.inc", "rvx-sdk/rv_api.h", "tools/a.py"):
            with self.subTest(name=name):
                self.assertEqual(self.check({name: "\n" * 2000}), [])

    def test_a_ceiling_follows_the_file_down(self):
        name = "usb-helper/big.c"
        for lines, findings in (
            (1501, [(name, 1, True)]),
            (1500, [(name, 1, False)]),
            (1499, [(name, 1, False)]),
            (900, [(name, 1, False)]),
        ):
            with self.subTest(lines=lines):
                self.assertEqual(
                    self.check({name: "\n" * lines}, {name: 1500}), findings
                )

    def test_a_ceiling_names_a_file(self):
        self.assertEqual(
            self.check({}, {"core/gone.c": 1500}), [("core/gone.c", 1, True)]
        )

    def test_includes_between_the_resident_payload_and_the_runtime(self):
        runtime, resident = "core/runtime/ui/a.c", "core/resident/ui/b.c"
        shared = '#include "resident/patch.h"\n#include "osos.h"\n'
        self.assertEqual(self.check({runtime: shared}), [])
        self.assertEqual(self.check({resident: '#include "runtime/runtime.h"\n'}), [])
        self.assertEqual(
            self.check({runtime: shared + '#include "resident/panic/panic.h"\n'}),
            [(runtime, 3, True)],
        )
        self.assertEqual(
            self.check({resident: '\n#include "runtime/ui/screen.h"\n'}),
            [(resident, 2, True)],
        )

    def test_other_spellings_of_an_include(self):
        name = "core/runtime/ui/a.c"
        for include in (
            '#include "../../resident/panic/panic.h"',
            '#include "runtime/../resident/panic/panic.h"',
            "#include <resident/panic/panic.h>",
            '  #  include "resident/panic/panic.h"',
        ):
            with self.subTest(include=include):
                self.assertEqual(self.check({name: include}), [(name, 1, True)])
        self.assertEqual(self.check({name: '#include "../../resident/patch.h"'}), [])

    def test_shared_headers(self):
        """The tables and Apple's declarations follow the rule. The list is short."""
        for name in ("core/runtime/a.inc", "core/apple/a.h"):
            with self.subTest(name=name):
                text = '#include "resident/panic/panic.h"'
                self.assertEqual(self.check({name: text}), [(name, 1, True)])
        name = "core/apple/a.h"
        self.assertEqual(
            self.check({name: '#include "resident/patch.h"'}), [(name, 1, True)]
        )

    def test_links(self):
        good = (
            "[a](b.md) [web](HTTPS://example.org/x) [part](#part) [b](b.md#part)\n"
            "```\n[code](none.md)\n```\n"
            '[t](b.md "T") [s](<c d.md>) [s](c%20d.md) [root](/docs/b.md) [up](../docs)\n'
            "[r]: b.md\n"
        )
        files = {"docs/b.md": "", "docs/c d.md": "", ".gitignore": "vendor/\n"}
        files["vendor/x.md"] = ""
        self.assertEqual(self.check({"docs/a.md": good, **files}), [])
        for bad in (
            "[gone](gone.md)",
            '[gone](gone.md "T")',
            "[gone](<gone file.md>)",
            "[r]: gone.md",
            "![picture](gone.png)",
            "[case](B.md)",
            "[ignored](../vendor/x.md)",
            "[outside](../../x.md)",
        ):
            with self.subTest(link=bad):
                self.assertEqual(
                    self.check({"docs/a.md": good + bad, **files}),
                    [("docs/a.md", 7, True)],
                )

    def test_firmware_addresses_in_docs(self):
        self.assertEqual(
            self.check({"docs/a.md": "x\n`0x0812abcd` 0x1000 0x22000000\n"}),
            [("docs/a.md", 2, True)],
        )
        for address in ("0x812abcd", "0x0812ABCD", "0X0812abcd"):
            with self.subTest(address=address):
                self.assertEqual(
                    self.check({"docs/sub/a.md": address}), [("docs/sub/a.md", 1, True)]
                )
        self.assertEqual(self.check({"rvx-sdk/docs/a.md": "0x0812abcd\n"}), [])


if __name__ == "__main__":
    unittest.main()
