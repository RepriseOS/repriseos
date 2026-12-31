# SPDX-License-Identifier: GPL-3.0-only
"""Compile the OSOS payload and resolve its patches into an assembly recipe."""

import json
import struct
from dataclasses import dataclass
from pathlib import Path

from . import core_assets, cost, declarations, rvx_runtime, rvx_texts
from .declarations import Kind
from .segments import Input, Recipe
from .symbols import require
from .toolchain import compile_payload

HEADER = Path(__file__).resolve().parents[2] / "rvx-sdk" / "osos-2.0.5.h"
BASE = next(
    int(line.split()[2], 0)
    for line in HEADER.read_text().splitlines()
    if line.startswith("#define OSOS_RUNTIME_BASE ")
)
IMAGE_HEADER_SIZE = 0x800
IMAGE_SIZE_FIELDS = (0xC, 0x10, 0x14)


@dataclass(frozen=True)
class PayloadLayout:
    start: int
    end: int
    limit: int
    load_offset: int

    @property
    def reserved_size(self):
        return self.limit - self.start


def arm_call(address, destination):
    delta = destination - address - 8
    if address % 4 or destination % 4 or not -(1 << 25) <= delta < (1 << 25):
        raise ValueError("ARM call out of range or unaligned")
    return 0xEB000000 | ((delta >> 2) & 0xFFFFFF)


def payload_units(source):
    """The C and assembly files of the resident payload, by file name."""
    return [
        (str(path.relative_to(source)), [])
        for path in sorted(
            (source / "resident").rglob("*"), key=lambda path: (path.name, path)
        )
        if path.suffix in (".c", ".S") and not path.name.endswith(".lds.S")
    ]


def check_sources(source):
    """Fails on a source file under core/ that no part of the build compiles."""
    built = {source / name for name, _ in payload_units(source)}
    built.update(rvx_runtime.runtime_sources(source))
    built.update(rvx_runtime.module_sources(source))
    skipped = [
        str(path.relative_to(source))
        for path in sorted(source.rglob("*"))
        if path.suffix in (".c", ".S")
        and not path.name.endswith(".lds.S")
        and path not in built
    ]
    if skipped:
        raise ValueError(f"The build compiles none of: {', '.join(skipped)}")


def build_recipe(
    source,
    directory,
    fingerprint,
    prefix,
    jobs,
    revision,
    version="0.0.0-dev",
    trace=False,
):
    check_sources(source)
    code, symbols = compile_payload(
        directory,
        source,
        payload_units(source),
        "resident/payload.lds.S",
        "payload",
        prefix,
        jobs,
        includes=(source / "apple", source.parent / "rvx-sdk"),
        thumb_symbols=True,
        absolute_symbols=source.parent / "rvx-sdk/osos-2.0.5.ld",
    )
    patches = declarations.collect(directory, "payload", prefix)
    used = require(symbols, "__payload_end") - require(symbols, "__payload_start")
    capacity = require(symbols, "__payload_limit") - require(symbols, "__payload_start")
    print(
        f"RepriseOS reservation: {used:,} / {capacity:,} bytes used; {capacity - used:,} free",
        flush=True,
    )
    display = "Development" if version.startswith("0.0.0-dev") else version
    copyright_lines = "\n".join(core_assets.firmware_credits().package.lines)
    defines = (
        f"-DREPRISE_COPYRIGHT={json.dumps(copyright_lines)}",
        f'-DREPRISE_VERSION_TEXT="{display}"',
        f'-DREPRISE_REVISION="{revision}"',
        f"-DREPRISE_BUILD_ID=0x{revision[:8]}u",
        *(("-DRVX_COST_TRACE",) if trace else ()),
    )
    texts = rvx_texts.catalog(source)
    rvx_texts.write(directory, texts)
    trailer, spec, overlays = rvx_runtime.build_trailer(
        source, directory, symbols, prefix, jobs, defines
    )
    libraries = {p.name for p in rvx_runtime.module_folders(source, "libraries")}
    cost.write(
        directory / "cost.json",
        cost.report(directory, used, capacity, trailer, overlays, libraries, prefix),
    )
    # The runtime's bitmaps and text pools follow the image and its
    # relocations, word-aligned.
    pools = list(texts.entries())
    trailer += bytes(-len(trailer) % 4) + core_assets.build(
        source / "runtime/assets", pools, overlays
    )
    print(
        "RVX text pools: "
        + ", ".join(f"{name.split('/')[1]} {len(data):,}" for name, data in pools)
        + " bytes",
        flush=True,
    )
    if capacity + len(trailer) > require(symbols, "__payload_capacity"):
        raise ValueError("RVX runtime exceeds the companion load limit")
    header = require(symbols, "rvx_trailer") - require(symbols, "__payload_start")
    if code[header : header + len(spec)] != bytes(len(spec)):
        raise ValueError("Invalid embedded runtime descriptor")
    code = code[:header] + spec + code[header + len(spec) :]
    return build(code, patches, symbols, fingerprint, trailer)


def payload_layout(code, symbols, original_size):
    layout = PayloadLayout(
        require(symbols, "__payload_start"),
        require(symbols, "__payload_end"),
        require(symbols, "__payload_limit"),
        require(symbols, "__osos_load_offset"),
    )
    if require(symbols, "__payload_file_offset") != original_size:
        raise ValueError("Payload file offset does not match OSOS")
    if (
        not layout.start <= layout.end <= layout.limit
        or len(code) > layout.reserved_size
    ):
        raise ValueError("Payload exceeds reserved memory")
    return layout


def resolve_write(patch, symbols, layout):
    address = patch.address
    value = patch.value if patch.kind == Kind.WORD else require(symbols, patch.symbol)
    if address % 4:
        raise ValueError(f"Unaligned patch at {address:#x}")
    if patch.kind != Kind.WORD and (
        value % 4 or not layout.start <= value <= layout.limit
    ):
        raise ValueError(f"Patch symbol outside payload or unaligned: {patch.symbol}")
    if patch.kind in (Kind.CALL, Kind.JUMP) and value >= layout.end:
        raise ValueError(f"Hook outside payload: {patch.symbol}")
    if patch.kind == Kind.CALL:
        value = arm_call(address, value)
    after = struct.pack("<I", value)
    if patch.kind == Kind.JUMP:
        after = struct.pack("<II", 0xE51FF004, value)
    offset = address - BASE + layout.load_offset
    if offset < layout.load_offset or len(patch.expected) != len(after):
        raise ValueError(f"Invalid native patch at {address:#x}")
    return offset, after


def resolve_patches(recipe, patches, symbols, layout):
    writes = []
    for patch in patches:
        offset, after = resolve_write(patch, symbols, layout)
        recipe.expect("osos", offset, patch.expected)
        writes.append((offset, after))
    return writes


def size_header_writes(recipe, original_size, output_size):
    before = struct.pack("<I", original_size - IMAGE_HEADER_SIZE)
    after = struct.pack("<I", output_size - IMAGE_HEADER_SIZE)
    writes = []
    for offset in IMAGE_SIZE_FIELDS:
        recipe.expect("osos", offset, before)
        writes.append((offset, after))
    return writes


def build(code, patches, symbols, fingerprint, trailer=b""):
    original_size = fingerprint["bytes"]
    layout = payload_layout(code, symbols, original_size)
    recipe = Recipe({"osos": fingerprint})
    writes = resolve_patches(recipe, patches, symbols, layout)
    writes.extend(
        size_header_writes(
            recipe, original_size, original_size + layout.reserved_size + len(trailer)
        )
    )
    recipe.overlay(Input("osos", 0, original_size), writes)
    recipe.overlay(code, [])
    recipe.zero(layout.reserved_size - len(code))
    if trailer:
        recipe.overlay(trailer, [])
    return recipe
