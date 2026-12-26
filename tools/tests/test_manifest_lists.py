#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Tests of manifest_lists.py, manifest_lists.c and the installer's parse() on
packages with the lists.

    python3 tools/tests/test_manifest_lists.py [--sizes]

--sizes prints the sizes of the real manifests with lists added. INSTALLER and
EXTENSIONS name other checkouts of the two repositories.
"""

import copy
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import tomllib

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
CORE = HERE.parents[1]
LOADER = CORE / "core/runtime/loader"
HOST = HERE / "manifest"
INSTALLER = Path(os.environ.get("INSTALLER", CORE.parent / "startup-installer"))
EXTENSIONS = Path(os.environ.get("EXTENSIONS", CORE.parent / "interface-sdk-ext"))
sys.path[:0] = [str(CORE / "rvx-sdk")]

import manifest  # noqa: E402
import manifest_lists as lists  # noqa: E402
import rvx  # noqa: E402

FIRMWARE = 0x660EB6FF
FUZZ_ROUNDS = 1_000_000
PACKAGE_RS = "src-tauri/src/extensions/package.rs"
SANITIZE = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
REQUEST = "https://github.com/RepriseOS/reversing/issues/123"
BL, BL_NE = 0xEB0119F6, 0x1B0119F6

BASE = {
    "id": "sample",
    "name": "Sample",
    "description": "What it does.",
    "version": "1.0.0",
    "author": "Who",
    "license": "GPL-3.0-only",
    "repository": "https://github.com/who/what",
    "api": "3.0",
    "category": "system",
    "module": [{"name": "main", "trigger": "always"}],
}


def document(**changes):
    return {**copy.deepcopy(BASE), **changes}


def site(index=0, **changes):
    return {
        "name": f"s{index}",
        "address": 0x08100000 + 4 * index,
        "kind": "call",
        "expected": BL,
        "argc": 4,
        **changes,
    }


def package(compiled, doc):
    modules = [(m["name"], rvx.MODULE.pack(*[0] * 7)) for m in doc["module"]]
    return rvx.pack_extension(compiled, modules, [], 3 << 16, FIRMWARE)[0]


def one_of_each():
    """A document for each list alone, with one entry and with all it holds."""
    many = [{"name": "main", "trigger": "always"}] + [
        {"name": f"m{i}", "trigger": "manual"} for i in range(1, 15)
    ]
    every = list(lists.EVENTS)
    others = [name for name in every if name != "track-ended"]
    raw = ["raw-sites"]
    yield "none", document()
    yield "capability", document(capabilities=["interface"])
    yield "capabilities", document(capabilities=list(lists.CAPABILITIES))
    yield "event", document(module=[{**BASE["module"][0], "events": ["song"]}])
    yield (
        "events",
        document(
            module=[{**m, "events": others if i else every} for i, m in enumerate(many)]
        ),
    )
    yield (
        "events of the last module",
        document(module=many[:-1] + [{**many[-1], "events": ["alarm"]}]),
    )
    yield "memory", document(memory="1k")
    yield "memory full", document(memory="65535k")
    yield "site", document(capabilities=raw, site=[site()])
    yield "stack", document(capabilities=raw, site=[site(stack=1)])
    yield (
        "conditional",
        document(
            capabilities=raw, site=[site(argc=0), site(1, argc=1, expected=BL_NE)]
        ),
    )
    yield (
        "raw sites",
        document(
            capabilities=raw,
            site=[
                site(i, stack=i % 4, expected=(i + 1) << 28 | 0x0B000001)
                for i in range(8)
            ],
        ),
    )
    yield "open_at_start", document(capabilities=["interface"], open_at_start="home")
    yield "read", document(reads=["data:playback-log"])
    yield "reads", document(reads=[f"content:Folder{i}" for i in range(8)])
    yield (
        "write",
        document(capabilities=["files-write"], writes=["/iPod_Control/iTunes"]),
    )
    yield (
        "writes",
        document(
            capabilities=["files-write"], writes=[f"/Müsik/{i}" for i in range(8)]
        ),
    )
    yield "request without a site", document(capabilities=raw, site_request=REQUEST)
    yield "request", document(capabilities=raw, site=[site()], site_request=REQUEST)


def everything():
    """Every list at its limit, beside every limit of the header."""
    return document(
        description="",
        libraries={"required": ["a", "b"], "optional": ["c", "d"]},
        content=["Aa", "Bb", "Cc", "Dd"],
        stability="beta",
        capabilities=list(lists.CAPABILITIES),
        memory="65535k",
        open_at_start="home",
        reads=[f"data:e{i}" for i in range(8)],
        writes=[f"/W{i}" for i in range(8)],
        site_request=REQUEST,
        site=[site(i, stack=3, expected=BL_NE if i % 2 else BL) for i in range(8)],
        module=[{"name": "main", "trigger": "always", "events": list(lists.EVENTS)}]
        + [
            {
                "name": f"m{i}",
                "trigger": "screen",
                "screens": [f"s{i}"],
                "events": list(lists.EVENTS)[1:],
            }
            for i in range(1, 15)
        ],
    )


def real_documents():
    """The manifest.toml of every extension, moved to 3.0."""
    for path in sorted(EXTENSIONS.glob("extensions/*/manifest.toml")):
        doc = tomllib.loads(path.read_text())
        doc["api"] = "3.0"
        yield path.parent.name, doc


def with_lists(doc, full):
    """A real document with lists: what iAP2 may need, or every list full."""
    doc = copy.deepcopy(doc)
    library = doc.get("library", False)
    capabilities = {"usb", "accessory", "pcm", "player", "background"}
    capabilities |= {"raw-sites"} if doc.get("site") else set()
    events = ["song", "play-state", "play-order", "queue", "position", "volume", "wake"]
    if full:
        capabilities = set(lists.CAPABILITIES)
        events = list(lists.EVENTS)
        doc["reads"] = [f"data:extension-{i}" for i in range(8)]
        doc["writes"] = [f"/iPod_Control/Folder{i}" for i in range(8)]
        if not library:
            doc["open_at_start"] = "home"
    else:
        doc["reads"] = ["data:other-extension"]
        doc["writes"] = ["/iPod_Control/iTunes"]
        capabilities.add("files-write")
    doc["capabilities"] = [c for c in lists.CAPABILITIES if c in capabilities]
    doc["memory"] = "256k"
    for i, module in enumerate(doc["module"]):
        module["events"] = [e for e in events if e != "track-ended" or not i]
    if doc.get("site"):
        doc["site_request"] = REQUEST
        for entry in doc["site"]:
            if full and entry["kind"] != "word":
                entry |= {"argc": 4, "stack": 3}
    return doc


class ListsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = Path(tempfile.mkdtemp())
        cls.addClassCleanup(shutil.rmtree, cls.folder)
        cls.host = cls.folder / "lists_host"
        subprocess.run(
            ["clang", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *SANITIZE]
            + [
                "-o",
                cls.host,
                f"-I{LOADER}",
                LOADER / "manifest_lists.c",
                HOST / "lists_host.c",
            ],
            check=True,
        )
        package_rs = INSTALLER / PACKAGE_RS
        cls.parse = None
        if not package_rs.exists():
            return
        source = package_rs.with_name("mod.rs").read_text()
        result = re.search(r"^type Result<T> = .*;$", source, re.M)[0]
        word = re.search(r"^fn word\(.*?^}$", source, re.M | re.S)[0]
        shim = cls.folder / "extensions.rs"
        shim.write_text(
            f'{result}\n{word}\n#[path = "{package_rs}"]\npub(crate) mod package;\n'
        )
        cls.parse = cls.folder / "installer"
        subprocess.run(
            ["rustc", "--edition=2021", "-o", cls.parse, HOST / "installer.rs"],
            env={**os.environ, "EXTENSIONS_RS": str(shim)},
            check=True,
        )

    def write(self, blobs):
        paths = []
        for index, blob in enumerate(blobs):
            path = self.folder / f"case{index}"
            path.write_bytes(blob)
            paths.append(path)
        return paths

    def run_host(self, *args):
        done = subprocess.run([self.host, *args], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr[-3000:])
        return done.stdout

    def decode(self, blobs):
        output = self.run_host("decode", *self.write(blobs))
        records = [
            [line.split("=", 1) for line in record.splitlines()]
            for record in output.split("end\n")[:-1]
        ]
        self.assertEqual(len(records), len(blobs))
        return records

    def result(self, blob):
        return self.decode([blob])[0][0][1]

    def assert_same(self, doc, record):
        def bits(names, known):
            return str(sum(1 << known[n] for n in names))

        expected = [["result", "ok"]]
        expected += [
            ["capabilities", bits(doc.get("capabilities", []), lists.CAPABILITIES)],
            ["memory", str(1024 * int(doc.get("memory", "0k")[:-1]))],
        ]
        expected += [
            ["events", bits(m.get("events", []), lists.EVENTS)] for m in doc["module"]
        ]
        expected += [
            [
                "raw",
                str(
                    s.get("stack", 0)
                    + 4 * (s["kind"] == "call" and s["expected"] >> 28 != 14)
                ),
            ]
            for s in doc.get("site", [])
        ]
        expected += [["reads", r] for r in doc.get("reads", [])]
        expected += [["writes", w] for w in doc.get("writes", [])]
        expected += [[k, doc[k]] for k in ("open_at_start", "site_request") if k in doc]
        self.assertEqual(record, expected)

    def documents(self):
        yield from one_of_each()
        yield "everything", everything()
        for name, doc in real_documents():
            yield (
                name,
                doc if "site" not in doc else {**doc, "capabilities": ["raw-sites"]},
            )
            yield f"{name} with lists", with_lists(doc, False)

    def test_round_trip(self):
        cases = list(self.documents())
        blobs = [manifest.compile_manifest(doc) for _, doc in cases]
        for (name, doc), record in zip(cases, self.decode(blobs)):
            with self.subTest(name):
                self.assert_same(doc, record)

    def test_core_libraries_need_no_package(self):
        doc = {"libraries": {"required": ["reprise", "dsp"], "optional": ["codec"]}}
        self.assertEqual(
            manifest.package_libraries(doc), (["dsp"], ["reprise", "codec"])
        )

    def test_empty_lists_change_nothing(self):
        doc = document(capabilities=[], reads=[], writes=[])
        doc["module"][0]["events"] = []
        self.assertEqual(lists.encode(doc), (0, b"", []))
        self.assertEqual(
            manifest.compile_manifest(doc), manifest.compile_manifest(BASE)
        )

    def check_installer(self, cases):
        if not self.parse:
            self.skipTest("no checkout of RepriseOS/startup-installer")
        blobs = [package(manifest.compile_manifest(doc), doc) for _, doc in cases]
        done = subprocess.run(
            [self.parse, *self.write(blobs)], capture_output=True, text=True, check=True
        )
        for (name, doc), line in zip(cases, done.stdout.splitlines(), strict=True):
            with self.subTest(name):
                required, _ = manifest.package_libraries(doc)
                self.assertEqual(
                    line,
                    f"ok|{doc['id']}|{doc['name']}|{doc['version']}|"
                    f"{','.join(required)}|0x30000|0x30000|"
                    f"{str(doc.get('library', False)).lower()}|{FIRMWARE:#x}",
                )

    def test_installer_reads_every_package(self):
        self.check_installer(list(self.documents()))

    def test_released_installers_hold_this_parser(self):
        """v0.3.4 is the first release that reads version 5 manifests."""
        for tag in ("v0.3.4", "v0.4.0", "v0.5.0"):
            done = subprocess.run(
                ["git", "-C", str(INSTALLER), "show", f"{tag}:{PACKAGE_RS}"],
                capture_output=True,
            )
            if done.returncode:
                self.skipTest(f"no tag {tag} in {INSTALLER}")
            self.assertEqual(done.stdout, (INSTALLER / PACKAGE_RS).read_bytes(), tag)

    def test_constants_match_the_header(self):
        text = (LOADER / "manifest_lists.h").read_text()
        events = (CORE / "rvx-sdk/rv_events.h").read_text()

        def members(enum, text=text):
            body = re.search(rf"enum {enum} {{(.*?)}};", text, re.S)[1]
            body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
            return [m.strip() for m in body.split(",") if m.strip()]

        def symbol(prefix, name):
            return prefix + name.upper().replace("-", "_").replace(" ", "_")

        self.assertEqual(
            members("rvx_capability")[:-1],
            [symbol("RVX_CAPABILITY_", n) for n in lists.CAPABILITIES],
        )
        self.assertEqual(
            members("rv_event", events)[1:-1],
            [symbol("RV_EVENT_", n) for n in lists.EVENTS],
        )
        self.assertIn(f"RVX_EVENT_COUNT = {len(lists.EVENTS) + 1},", text)
        self.assertEqual(list(lists.CAPABILITIES.values()), list(range(13)))
        self.assertEqual(list(lists.EVENTS.values()), list(range(1, 19)))
        self.assertEqual(
            members("rvx_list_flags")[:-1],
            [
                f"{symbol('RVX_LIST_', n)} = 1 << {bit.bit_length() - 1}"
                for n, bit in lists.FLAGS.items()
            ],
        )
        self.assertIn(f"RVX_LIST_TEXTS_MAX = {lists.MAX_TEXTS},", text)

    def test_constants_match_manifest_py(self):
        self.assertEqual(lists.HEADER_BYTES, manifest.HEADER.size)
        self.assertEqual(lists.SITE_BYTES, manifest.SITE.size)
        self.assertEqual(lists.MODULE_BYTES, manifest.MODULE.size)
        self.assertFalse(sum(lists.FLAGS.values()) & 7)

    def test_unknown_bits_are_too_new(self):
        for bit in range(11, 32):
            blob = bytearray(manifest.compile_manifest(everything()))
            struct.pack_into(
                "<I", blob, 12, struct.unpack_from("<I", blob, 12)[0] | 1 << bit
            )
            self.assertEqual(self.result(blob), "too-new", bit)
        for doc, bit in (
            (document(capabilities=["usb"]), 13),
            (document(module=[{**BASE["module"][0], "events": ["song"]}]), 19),
            (document(capabilities=["raw-sites"], site=[site(stack=1)]), 32 + 3),
        ):
            blob = bytearray(manifest.compile_manifest(doc))
            at = len(blob) - struct.unpack_from("<I", blob, 24)[0]
            blob[at + bit // 8] |= 1 << bit % 8
            self.assertEqual(self.result(blob), "too-new", bit)

    def test_damaged_lists_are_unreadable(self):
        strings = manifest.HEADER.size + manifest.MODULE.size
        sited = strings + manifest.SITE.size

        def damaged(doc, at, value):
            blob = bytearray(manifest.compile_manifest(doc))
            blob[at : at + len(value)] = value
            return blob

        raw = {"capabilities": ["raw-sites"]}
        one = document(**raw, site=[site(stack=1)])
        plain = document(**raw, site=[site()])
        call = manifest.HEADER.size
        cases = {
            "no capability": damaged(document(capabilities=["usb"]), strings, bytes(4)),
            "no event": damaged(
                document(module=[{**BASE["module"][0], "events": ["song"]}]),
                strings,
                bytes(4),
            ),
            "event 0": damaged(
                document(module=[{**BASE["module"][0], "events": ["song"]}]),
                strings,
                b"\3",
            ),
            "event 0 of the first of two modules": damaged(
                document(
                    module=[
                        {**BASE["module"][0], "events": ["song"]},
                        {"name": "b", "trigger": "manual", "events": ["song"]},
                    ]
                ),
                strings + manifest.MODULE.size,
                b"\3",
            ),
            "no memory": damaged(document(memory="1k"), strings, bytes(2)),
            "no reads": damaged(document(reads=["data:a"]), strings, b"\0"),
            "nine reads": damaged(
                document(reads=[f"data:a{i}" for i in range(8)]), strings, b"\x09"
            ),
            "an empty read": damaged(document(reads=["data:a"]), strings + 1, b"\0"),
            "no screen": damaged(
                document(capabilities=["interface"], open_at_start="a"),
                strings + 4,
                b"\0",
            ),
            "raw site without its capability": damaged(plain, sited, b"\1\0\0\0"),
            "writes without its capability": damaged(
                document(capabilities=["files-write"], writes=["/a"]),
                strings,
                b"\1\0\0\0",
            ),
            "open_at_start without interface": damaged(
                document(capabilities=["interface"], open_at_start="a"),
                strings,
                b"\2\0\0\0",
            ),
            "an empty raw list": damaged(one, sited + 4, b"\0"),
            "stack after three registers": damaged(one, call + 9, b"\3"),
            "stack of a word": damaged(one, call + 8, b"\4"),
            "a condition the BL lacks": damaged(one, sited + 4, b"\5"),
            "a condition the list lacks": damaged(plain, call + 7, b"\x1b"),
            "a branch without link": damaged(plain, call + 7, b"\xea"),
            "a branch without link with the condition bit": damaged(
                document(**raw, site=[site(expected=BL_NE)]), call + 7, b"\x1a"
            ),
            "a BLX with the condition bit": damaged(
                document(**raw, site=[site(expected=BL_NE)]), call + 7, b"\xfb"
            ),
            "a condition of a vtable": damaged(
                document(**raw, site=[site(expected=BL_NE)]), call + 8, b"\1"
            ),
        }
        for (name, blob), record in zip(cases.items(), self.decode(cases.values())):
            with self.subTest(name):
                self.assertEqual(record, [["result", "unreadable"]])

    def test_encoder_refuses(self):
        raw = {"capabilities": ["raw-sites"]}
        files = {"capabilities": ["files-write"]}
        for reason, doc in (
            ("not one of", document(capabilities=["root"])),
            ("repeats", document(capabilities=["usb", "usb"])),
            ("list of strings", document(capabilities="usb")),
            ("not one of", document(module=[{"name": "main", "events": ["none"]}])),
            (
                "one module",
                document(
                    module=[
                        {**BASE["module"][0], "events": ["track-ended"]},
                        {"name": "b", "trigger": "manual", "events": ["track-ended"]},
                    ]
                ),
            ),
            ("memory", document(memory="0k")),
            ("memory", document(memory="64m")),
            ("memory", document(memory=256)),
            ("raw-sites", document(site=[site()])),
            ("files-write", document(writes=["/a"])),
            ("interface", document(open_at_start="home")),
            ("a text", document(capabilities=["interface"], open_at_start="")),
            (
                "a library",
                document(capabilities=["interface"], open_at_start="a", library=True),
            ),
            ("0 to 3", document(**raw, site=[site(stack=4)])),
            ("0 to 3", document(**raw, site=[site(stack=True)])),
            ("argc = 4", document(**raw, site=[site(stack=1, argc=3)])),
            ("argc = 4", document(**raw, site=[site(stack=1, kind="word")])),
            ("raw-sites", document(site_request=REQUEST)),
            ("issue", document(**raw, site=[site()], site_request="https://a.b/1")),
            ("own folder", document(reads=["data:sample"])),
            ("own folder", document(reads=["content:Themes"], content="Themes")),
            ("the core", document(reads=["content:Logs"])),
            ("extension id", document(reads=["asset:a"])),
            ("extension id", document(reads=["data:../a"])),
            ("at most 8", document(reads=[f"data:a{i}" for i in range(9)])),
            ("the core", document(**files, writes=["/reprise/Logs"])),
            ("root", document(**files, writes=["Music"])),
            ("root", document(**files, writes=["/a:b"])),
            ("root", document(**files, writes=[""])),
            ("root", document(**files, writes=["/Reprise\u200d"])),
            ("root", document(**files, writes=["/a\x85"])),
            ("root", document(**files, writes=["/REPRIS~1/Logs"])),
            ("the core", document(**files, writes=["/Reprise"])),
            ("bad folder", document(**files, writes=["/"])),
            ("bad folder", document(**files, writes=["/a "])),
            ("bad folder", document(**files, writes=["/ a"])),
            ("bad folder", document(**files, writes=["/a/../Reprise"])),
            ("bad folder", document(**files, writes=["/Reprise."])),
            ("bad folder", document(**files, writes=["//Reprise"])),
            ("repeats", document(**files, writes=["/a", "/A"])),
        ):
            with self.subTest(reason=reason, doc=doc):
                with self.assertRaisesRegex(ValueError, reason):
                    lists.encode(doc)

    def test_a_blx_is_no_conditional_call(self):
        self.assertTrue(lists.is_conditional(site(expected=BL_NE)))
        self.assertFalse(lists.is_conditional(site(expected=BL)))
        self.assertFalse(lists.is_conditional(site(expected=0xFB0119F6)))

    def test_size_limit(self):
        doc = everything()
        spare = 1024 - lists.check_size(doc, lists.encode(doc))
        self.assertGreaterEqual(spare, 0)
        doc["description"] = "d" * spare
        compiled = manifest.compile_manifest(doc)
        self.assertEqual(len(compiled), 1024)
        self.assert_same(doc, self.decode([compiled])[0])
        self.check_installer([("1,024 bytes", doc)])
        doc["description"] += "d"
        with self.assertRaisesRegex(
            ValueError, "1025 bytes, the core reads 1024. Shorten"
        ):
            manifest.compile_manifest(doc)

    def test_size_error_names_the_largest_items(self):
        doc = document(
            description="d" * 500,
            note="n" * 400,
            reads=[f"data:{'x' * 20}{i}" for i in range(8)],
        )
        with self.assertRaises(ValueError) as caught:
            manifest.compile_manifest(doc)
        self.assertIn(
            "The largest items: description 501, note 401, reads 217, ",
            str(caught.exception),
        )

    def test_fuzz(self):
        blobs = [manifest.compile_manifest(doc) for _, doc in one_of_each()]
        blobs.append(manifest.compile_manifest(everything()))
        blobs += [
            manifest.compile_manifest(with_lists(doc, False))
            for name, doc in real_documents()
            if name in ("iap2", "appearance")
        ]
        print(self.run_host("fuzz", str(FUZZ_ROUNDS), *self.write(blobs)), end="")

    def test_largest_real_manifest(self):
        for name, doc in real_documents():
            with self.subTest(name):
                self.assertLessEqual(
                    len(manifest.compile_manifest(with_lists(doc, True))), 1024
                )


def sizes():
    rows = []
    for name, doc in real_documents():
        today = len(manifest.compile_manifest({**doc, "api": "3.0"}))
        rows.append((today, name, doc))
    for today, name, doc in sorted(rows, key=lambda row: -row[0])[:5]:
        likely, full = (with_lists(doc, f) for f in (False, True))
        print(
            f"{name}: {today} bytes, {len(manifest.compile_manifest(likely))} with likely lists,"
            f" {len(manifest.compile_manifest(full))} with every list full"
        )
    print("everything at its limit:", len(manifest.compile_manifest(everything())))


if __name__ == "__main__":
    if "--sizes" in sys.argv:
        sizes()
    else:
        unittest.main()
