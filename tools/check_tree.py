#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check file sizes, documentation links and the includes between the parts of
the core. AGENTS.md describes the rules. Anchors in links are not checked.

tools/check_tree.py         check the repository
tools/check_tree.py --root  check another folder
"""

import argparse
import posixpath
import re
import subprocess
import sys
from pathlib import Path
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parents[1]

# Lines in a C, header or assembly file: a warning above the first, a failure
# above the second.
TARGET_LINES = 800
MAX_LINES = 1000
SIZED_FOLDERS = ("core/", "boot/", "usb-helper/")
SIZED_SUFFIXES = (".c", ".h", ".S")
# Files above the maximum and the most lines each may have.
CEILINGS = {
    "usb-helper/hfs-upload.c": 1552,
}

# The resident payload and the runtime are linked apart. A file below a folder
# may include these headers of the other folders.
SHARED_HEADERS = {
    "core/runtime/": {
        "core/resident/": {
            "string_equal.h",
            "patch.h",
            "panic/recovery.h",
            "settings/store.h",
        },
    },
    "core/resident/": {"core/runtime/": {"runtime.h", "host.h"}},
    "core/apple/": {"core/resident/": set(), "core/runtime/": set()},
}
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*["<]([^">]+)[">]', re.MULTILINE)

# [text](target "title") and [name]: target. A target can stand in <>.
LINK = re.compile(
    r"(?:\]\(|^ {0,3}\[[^\]\n]+\]:)[ \t]*(?:<([^>\n]+)>|([^)\s]+))", re.MULTILINE
)
FENCE = re.compile(r"^```.*?^```", re.MULTILINE | re.DOTALL)
# An address in the part of Apple's OS image that runs from DRAM.
ADDRESS = re.compile(r"\b0x0?8[0-9a-f]{6}\b", re.IGNORECASE)


def listed(root):
    """The files below `root` that Git tracks or would add, relative to it."""
    listing = subprocess.check_output(
        ["git", "-C", str(root), "ls-files", "-z", "-co", "--exclude-standard"]
    )
    names = set(listing.decode().split("\0")) - {""}
    return sorted(name for name in names if (root / name).is_file())


def size_findings(name, text):
    """(line, message, fails) for a source file with too many lines."""
    if not name.startswith(SIZED_FOLDERS) or not name.endswith(SIZED_SUFFIXES):
        return
    lines = len(text.splitlines())
    limit = CEILINGS.get(name, MAX_LINES)
    if lines > limit:
        yield 1, f"{lines} lines, at most {limit}: split the file", True
    elif name in CEILINGS and lines <= MAX_LINES:
        yield 1, f"{lines} lines: remove the file from CEILINGS", False
    elif name in CEILINGS and lines < limit:
        yield 1, f"{lines} lines: lower its entry in CEILINGS from {limit}", False
    elif lines > TARGET_LINES:
        yield 1, f"{lines} lines, aim for {TARGET_LINES}", False


def include_findings(name, text):
    for folder, others in SHARED_HEADERS.items():
        if not name.startswith(folder) or not name.endswith((*SIZED_SUFFIXES, ".inc")):
            continue
        for match in INCLUDE.finditer(text):
            # Relative to the file, or to core/ on the include path.
            for base in (posixpath.dirname(name), "core"):
                header = posixpath.normpath(posixpath.join(base, match[1]))
                for other, shared in others.items():
                    if header.startswith(other) and header[len(other) :] not in shared:
                        line = text.count("\n", 0, match.start(1)) + 1
                        yield line, f"{folder} may not include {header}", True


def document_findings(name, text, targets):
    """`targets` holds the files and folders a link may lead to."""
    if not name.endswith(".md"):
        return
    # Fenced code keeps its length, so that line numbers stay right.
    prose = FENCE.sub(lambda match: re.sub(r"[^\n]", " ", match[0]), text)
    for match in LINK.finditer(prose):
        link = match[1] or match[2]
        path = unquote(link.split("#")[0].split("?")[0])
        if not path or re.match(r"[a-z][a-z0-9+.-]*:", link, re.IGNORECASE):
            continue
        base = "" if path.startswith("/") else posixpath.dirname(name)
        target = posixpath.normpath(posixpath.join(base, path.lstrip("/")))
        if target not in targets:
            line = prose.count("\n", 0, match.start()) + 1
            yield line, f"no file at {link}", True
    if name.startswith("docs/"):
        for match in ADDRESS.finditer(text):
            line = text.count("\n", 0, match.start()) + 1
            yield line, f"{match[0]}: use its name from osos-2.0.5.h", True


def check(root):
    """(file, line, message, fails) for each finding."""
    names = listed(root)
    targets = {str(p) for name in names for p in (Path(name), *Path(name).parents)}
    for name in CEILINGS:
        if name not in names:
            yield name, 1, "no such file: remove it from CEILINGS", True
    for name in names:
        if not name.endswith((*SIZED_SUFFIXES, ".inc", ".md")):
            continue
        text = (root / name).read_text(encoding="utf-8")
        for finding in (
            *size_findings(name, text),
            *include_findings(name, text),
            *document_findings(name, text, targets),
        ):
            yield name, *finding


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--root", type=Path, default=ROOT)
    args = parser.parse_args(argv)
    failed = False
    for name, line, message, fails in check(args.root):
        failed |= fails
        level = "error" if fails else "warning"
        # GitHub shows this form as an annotation on the file.
        print(f"::{level} file={name},line={line}::{name}:{line}: {message}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
