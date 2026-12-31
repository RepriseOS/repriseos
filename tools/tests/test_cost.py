# SPDX-License-Identifier: GPL-3.0-only
"""The memory report of a build and the reader of the memory trace."""

import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import cost
import trace_memory as trace
from recipe import cost as recipe_cost

CORE = {
    "fixed": {"used": 100, "reserved": 4096},
    "runtime": {"retained": 1000, "boot": 50},
    "modules": {"player": {"memory": 700}, "events": {"memory": 300}},
    "providers": {"rv_player_get": "player"},
    "declared": {"events": "events"},
}


def module(trigger, image, core=(), events=()):
    return {
        "trigger": trigger,
        "image": image,
        "exports": 8,
        "imports": {"core": list(core)},
        "events": list(events),
    }


def report(name, **modules):
    return {"id": name, "modules": modules, "always_assets": 0}


class CostTests(unittest.TestCase):
    def test_a_shared_library_counts_once_and_later_modules_stay_apart(self):
        values = cost.total(
            CORE,
            {
                "a": report("a", main=module("always", 10, ["rv_player_get"])),
                "b": report(
                    "b",
                    main=module(
                        "always", 20, ["rv_player_get", "rv_ui_push"], ["song"]
                    ),
                    page=module("screen", 500),
                    fx=module("setting", 40),
                ),
            },
        )
        self.assertEqual(values["linked"], 4096 + 1000 + 18 + 28 + 700)
        self.assertEqual(values["declared libraries, apart"], 300)
        self.assertEqual(values["screen modules, apart"], 508)
        self.assertEqual(values["setting modules, apart"], 48)

    def test_the_linked_limit_needs_the_packages(self):
        values = {"fixed": 1, "retained": cost.LIMITS["retained"] + 1, "linked": 10**9}
        self.assertEqual(cost.over(values, False), ["retained"])
        self.assertEqual(cost.over(values, True), ["retained", "linked"])

    def test_two_reports_of_one_package_must_agree(self):
        with tempfile.TemporaryDirectory() as folder:
            for number, size in enumerate((1, 2)):
                path = Path(folder) / str(number) / "a.cost.json"
                path.parent.mkdir()
                path.write_text(json.dumps(report("a", main=module("always", size))))
            with self.assertRaisesRegex(ValueError, "two different"):
                cost.packages(folder)

    def test_a_module_of_the_trailer(self):
        data = struct.pack("<6I", 0x564F5652, 1, 8, 20, 1, 2) + bytes(8 + 6)
        self.assertEqual(
            recipe_cost.module("library", data),
            {
                "kind": "library",
                "memory": 20,
                "stored": 8,
                "bss": 12,
                "relocations": 3,
                "read": 38,
            },
        )


class TraceTests(unittest.TestCase):
    def ram(self, written, records):
        ring = [bytes(trace.RECORD.size)] * 4
        for number, (kind, owner, size) in enumerate(records):
            ring[number % 4] = trace.RECORD.pack(number, kind, 1, 0, owner, 0, size, 9)
        header = trace.HEADER.pack(trace.MAGIC, 1, 4, trace.RECORD.size, written, 5, 2)
        # The image on the way to its place holds the same name and no records.
        return trace.MAGIC + bytes(64) + header + b"".join(ring) + bytes(8)

    def test_a_ring_that_wrapped_counts_what_it_lost(self):
        records = [(1, 7, 100), (1, 7, 50), (2, 7, 50), (1, 8, 30), (2, 8, 30)]
        header, found, lost = trace.read(self.ram(5, records))
        self.assertEqual((header["written"], lost, len(found)), (5, 1, 4))
        self.assertEqual([r[0] for r in found], [1, 2, 3, 4])
        self.assertEqual(trace.held(found), {7: 0, 8: 0})

    def test_a_memory_without_a_trace(self):
        with self.assertRaisesRegex(ValueError, "--trace"):
            trace.read(bytes(256))


if __name__ == "__main__":
    unittest.main()
