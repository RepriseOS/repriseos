#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""What a build of the core and a set of packages take in memory, from the numbers
the linker gave them.

tools/cost.py                            the core of this tree
tools/cost.py --packages FOLDER          and every *.cost.json below FOLDER
tools/cost.py --against OLD.json         with the change since a saved report
tools/cost.py --limits                   fail when a total is above its limit

The linked total is the fixed reservation, the runtime that stays, the main module
of every package and each core library one of them imports from, once each. Heap
blocks, texts, stacks, caches and what loads later are not in it: these are sizes of
code and static data, not measured memory. Nor is the library moves, which loads for a
module whose screens declare a move of their own: no manifest names those."""

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# API 2.73 with the 47 packages of its extension tree.
LIMITS = {"fixed": 28_672, "retained": 86_200, "linked": 450_316}


def packages(folder):
    """The reports below `folder` by package id. A package built twice counts once
    and has to give the same report both times."""
    found = {}
    for path in sorted(Path(folder).rglob("*.cost.json")):
        report = json.loads(path.read_text())
        if found.setdefault(report["id"], report) != report:
            raise ValueError(f"{report['id']} has two different reports below {folder}")
    if not found:
        raise ValueError(f"no *.cost.json below {folder}")
    return found


def uses(core, module):
    """The core libraries a module loads: those it imports from and those its
    manifest asks for."""
    imported = {
        core["providers"][name]
        for name in module["imports"].get("core", [])
        if name in core["providers"]
    }
    declared = {library for key, library in core["declared"].items() if module.get(key)}
    return imported, declared - imported


def total(core, reports):
    """The report of a whole build."""
    mains = [
        module
        for report in reports.values()
        for module in report["modules"].values()
        if module["trigger"] == "always"
    ]
    imported, declared = set(), set()
    for module in mains:
        direct, more = uses(core, module)
        imported |= direct
        declared |= more
    declared -= imported

    def memory(names):
        return sum(core["modules"][name]["memory"] for name in names)

    def images(trigger):
        return sum(
            module["image"] + module["exports"]
            for report in reports.values()
            for module in report["modules"].values()
            if module["trigger"] == trigger
        )

    fixed, retained = core["fixed"]["reserved"], core["runtime"]["retained"]
    return {
        "fixed used": core["fixed"]["used"],
        "fixed": fixed,
        "retained": retained,
        "boot only": core["runtime"]["boot"],
        "packages": len(reports),
        "main modules": images("always"),
        "imported libraries": memory(imported),
        "linked": fixed + retained + images("always") + memory(imported),
        "declared libraries, apart": memory(declared),
        "screen modules, apart": images("screen"),
        "setting modules, apart": images("setting"),
        "manual modules, apart": images("manual"),
        "assets in memory, apart": sum(r["always_assets"] for r in reports.values()),
        "libraries": {
            "imported": sorted(imported),
            "declared": sorted(declared),
        },
    }


def lines(new, old=None):
    for key, value in new.items():
        if isinstance(value, dict):
            continue
        line = f"{key:<28}{value:>10,}"
        if old:
            line += f"{value - old.get(key, 0):>+10,}"
        if key in LIMITS:
            line += f"   limit {LIMITS[key]:,}, {value - LIMITS[key]:+,}"
        yield line
    for key, names in new["libraries"].items():
        yield f"{key} libraries: {', '.join(names) or 'none'}"


def over(values, whole):
    """The totals above their limit. The linked total counts for the whole set."""
    return [
        key
        for key, limit in LIMITS.items()
        if values[key] > limit and (whole or key != "linked")
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument(
        "--core", type=Path, default=ROOT / ".build/payload/cost.json", metavar="JSON"
    )
    parser.add_argument("--packages", type=Path, metavar="FOLDER")
    parser.add_argument("--against", type=Path, metavar="JSON")
    parser.add_argument("--save", type=Path, metavar="JSON")
    parser.add_argument("--limits", action="store_true")
    args = parser.parse_args()
    try:
        core = json.loads(args.core.read_text())
        values = total(core, packages(args.packages) if args.packages else {})
        old = json.loads(args.against.read_text()) if args.against else None
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print("\n".join(lines(values, old)))
    if args.save:
        args.save.write_text(json.dumps(values, indent=1) + "\n")
    failed = over(values, bool(args.packages)) if args.limits else []
    if failed:
        print(f"over the limit: {', '.join(failed)}", file=sys.stderr)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
