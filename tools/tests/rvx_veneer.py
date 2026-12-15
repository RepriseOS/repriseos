# SPDX-License-Identifier: GPL-3.0-only
"""Check an ARM-to-Thumb call in a package built with the release SDK."""

import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, sys.argv[1])
import rvx

sdk = Path(sys.argv[1]).resolve()
prefix = os.environ.get("CROSS_COMPILE", "arm-elf-eabi-")
with tempfile.TemporaryDirectory() as directory:
    root = Path(directory) / "hello"
    root.mkdir()
    shutil.copy(sdk / "examples/hello/manifest.toml", root)
    shutil.copy(sdk / "examples/hello/credits.toml", root)
    (root / "Makefile").write_text(
        "main_ARM_SOURCES := caller.S\nmain_SOURCES := helper.S\ninclude $(SDK)/rv.mk\n"
    )
    # Force a short interworking call regardless of how libgcc was built.
    (root / "caller.S").write_text(
        ".arch armv4t\n.arm\n.global rv_module_entry\n"
        "rv_module_entry:\n push {r4, lr}\n bl helper\n pop {r4, lr}\n bx lr\n"
    )
    (root / "helper.S").write_text(
        ".thumb\n.global helper\n.thumb_func\nhelper:\n movs r0, #0\n bx lr\n"
    )
    subprocess.run(
        ["make", "-s", f"SDK={sdk}", f"PYTHON={sys.executable} -B"],
        cwd=root,
        check=True,
    )
    symbols = rvx.symbols(prefix, root / "build/main.elf")
    package = (root / "build/hello.rvx").read_bytes()
    _, entries = rvx.unpack(package)
    start = entries[0]["offset"] + rvx.MODULE.size
    veneer = symbols["__helper_from_arm"]
    # The ADD in the position-independent veneer reads PC at veneer + 12.
    load, add, branch, delta = struct.unpack_from("<IIIi", package, start + veneer)
    assert (load, add, branch) == (0xE59FC004, 0xE08FC00C, 0xE12FFF1C)
    assert veneer + 12 + delta == symbols["helper"]
