# SPDX-License-Identifier: GPL-3.0-only
"""Link the builtin RVX host independently of its guest heap address."""

import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor

from . import rvx_exports
from .symbols import read, require
from .toolchain import FLAGS, run

RUNTIME_CFLAGS = ("-flto", "-fno-inline-functions-called-once")
# libgcc's switch helpers are reached by a short call, which a module outside
# the runtime cannot make.
LIBRARY_CFLAGS = (*RUNTIME_CFLAGS, "-fno-jump-tables")
WORD = struct.Struct("<I")


def relocation_words(raw, mirror, base, memory_size):
    """Find the internal pointers that move with the image's link address."""
    if len(raw) != len(mirror) or len(raw) % WORD.size:
        raise ValueError("RVX runtime changes layout at the second link address")
    relocations = []
    for offset in range(0, len(raw), WORD.size):
        original = WORD.unpack_from(raw, offset)[0]
        moved = WORD.unpack_from(mirror, offset)[0]
        if moved == original:
            continue
        if original > memory_size or moved != original + base:
            raise ValueError(f"Non-relocatable RVX word at {offset:#x}")
        index = offset // WORD.size
        if index > 0xFFFF:
            raise ValueError(f"RVX relocation at {offset:#x} exceeds the 16-bit index")
        relocations.append(index)
    return relocations


def runtime_sources(source):
    """The C files of the runtime by file name, then the SDK's, without the
    overlays and core libraries."""
    apart = ("overlays", "libraries")
    sources = sorted(
        (
            path
            for folder in (source / "runtime").iterdir()
            if folder.is_dir() and folder.name not in apart
            for path in folder.rglob("*.c")
        ),
        key=lambda path: path.name,
    )
    sources.append(source.parent / "rvx-sdk/rv_libc.c")
    names = [path.name for path in sources]
    if len(set(names)) != len(names):
        raise ValueError("Two runtime files have the same name")
    return sources


def module_sources(source):
    """The C files of the core overlays and core libraries."""
    return sorted(
        [
            *(source / "runtime/overlays").glob("*.c"),
            *(source / "runtime/libraries").glob("*/*.c"),
        ]
    )


def include_flags(source, directory):
    folders = (source, source / "apple", directory, source.parent / "rvx-sdk")
    return [flag for folder in folders for flag in ("-I", folder)]


def build_trailer(source, directory, resident, prefix, jobs, defines=()):
    out = directory / "rvx"
    out.mkdir(exist_ok=True)
    sources = runtime_sources(source)
    # The core libraries compile first: the runtime's export table names the
    # library of each export one of them defines.
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        libraries = list(
            pool.map(
                lambda folder: compile_library(
                    folder, out, source, directory, prefix, defines
                ),
                sorted(
                    p for p in (source / "runtime/libraries").glob("*") if p.is_dir()
                ),
            )
        )
    taken = {path.stem for path in (source / "runtime/overlays").glob("*.c")}
    for name, _, _, _ in libraries:
        if name in taken:
            raise ValueError(f"A core overlay and a core library are both named {name}")
    moved = {}
    for index, (name, _, _, exports) in enumerate(libraries):
        for export in exports:
            if export in moved:
                raise ValueError(f"Two core libraries define {export}")
            moved[export] = index
    rvx_exports.write(directory, moved=moved)
    text = (
        "".join(
            f"#define RVX_LIBRARY_{name.upper()} {index}\n"
            for index, (name, _, _, _) in enumerate(libraries)
        )
        + f"#define RVX_LIBRARIES {len(libraries)}\n#define RVX_LIBRARY_NAMES "
        + " ".join(
            f"{rvx_exports.manifest.fnv1a(name):#010x}u," for name, _, _, _ in libraries
        )
        + "\n"
    )
    listing = directory / "rvx_libraries.inc"
    if not listing.exists() or listing.read_text() != text:
        listing.write_text(text)

    def compile_unit(path):
        obj = path.with_suffix(".o").name
        run(
            [
                prefix + "gcc",
                *FLAGS,
                *RUNTIME_CFLAGS,
                *defines,
                *(
                    ["-fno-tree-loop-distribute-patterns"]
                    if path.name == "rv_libc.c"
                    else []
                ),
                "-mthumb",
                "-std=c99",
                *include_flags(source, directory),
                "-c",
                path,
                "-o",
                obj,
            ],
            out,
        )
        return obj

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        objects = list(pool.map(compile_unit, sources))
        overlays = list(
            pool.map(
                lambda path: compile_overlay(
                    path, out, source, directory, prefix, defines
                ),
                sorted((source / "runtime/overlays").glob("*.c")),
            )
        )
    # LTO keeps a symbol an overlay or a library names global under its own
    # name.
    needed = sorted(
        {name for _, _, names in overlays for name in names}
        | {name for _, _, names, _ in libraries for name in names}
    )

    # Keep the fixed firmware addresses in local veneers so the compiler
    # can use normal relative calls within the loadable code.
    functions = [
        "__aeabi_idiv",
        "__aeabi_idivmod",
        "__aeabi_uidiv",
        "__aeabi_uidivmod",
        "cfw_store_get",
        "cfw_records_load",
        "cfw_records_save",
        "cfw_restart_device",
        "cfw_recovery_release",
        "cfw_rvx_lock",
        "cfw_rvx_unlock",
        "cfw_rvx_sync",
        "cfw_rvx_write",
    ]
    assembly = [".syntax unified", ".cpu arm926ej-s", ".arm", ".text", ".balign 4"]
    for name in functions:
        assembly.extend(
            [
                f".global {name}",
                f".type {name},%function",
                f"{name}:",
                "ldr ip,[pc,#0]",
                "bx ip",
                f".word {require(resident, name):#x}",
            ]
        )
    # GCC can request either the AEABI or the libgcc name before LTO completes.
    for alias, target in [("__divsi3", "__aeabi_idiv"), ("__udivsi3", "__aeabi_uidiv")]:
        assembly.extend([f".global {alias}", f".set {alias}, {target}"])
    (out / "imports.S").write_text("\n".join(assembly) + "\n")
    run([prefix + "gcc", *FLAGS, "-c", "imports.S", "-o", "imports.o"], out)
    absolute = [
        "__rvx_reserved_start",
        "__rvx_reserved_end",
        "rvx_vectors",
        "rvx_insert_vector",
        "rvx_insert_slot",
        "rvx_chains",
        "rvx_trailer",
        "cfw_rvx_running",
        "cfw_sleep_count",
        "__payload_limit",
        "__payload_start",
    ]
    layout = (
        "\n".join(f"{n} = {require(resident, n):#x};" for n in absolute)
        + """
SECTIONS {
    . = RVX_BASE;
    .image : { KEEP(*(.rvx.exports)) *(.text*) *(.rodata*) __rvx_data_start = .; *(.data*) __rvx_data_end = .; . = ALIGN(4); }
    .bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(4); }
    __runtime_end = .;
    /DISCARD/ : { *(.comment) *(.ARM.attributes) *(.ARM.exidx*) *(.ARM.extab*) }
}
"""
    )
    (out / "image.lds").write_text(layout)

    def link_at(base):
        name = f"link-{base:x}"
        run(
            [
                prefix + "gcc",
                "-mcpu=arm926ej-s",
                "-mthumb-interwork",
                *RUNTIME_CFLAGS,
                "-nostdlib",
                "-Wl,-u,memset",
                *(f"-Wl,-u,{name}" for name in needed),
                f"-Wl,--defsym,RVX_BASE={base}",
                "-Wl,-T,image.lds",
                *objects,
                "imports.o",
                "-lgcc",
                "-o",
                name + ".elf",
            ],
            out,
        )
        run([prefix + "objcopy", "-O", "binary", name + ".elf", name + ".bin"], out)
        data = (out / (name + ".bin")).read_bytes()
        syms = read(out / (name + ".elf"), prefix)
        if require(syms, "rvx_exports") != base:
            raise ValueError("Unexpected runtime entry")
        return data, require(syms, "__runtime_end") - base, out / (name + ".elf")

    raw, memory, raw_elf = link_at(0)
    mirror_base = 0x10000
    mirror, mirror_memory, mirror_elf = link_at(mirror_base)
    if mirror_memory != memory:
        raise ValueError("RVX runtime changes memory size at the second link address")
    relocs = relocation_words(raw, mirror, mirror_base, memory)

    # Check the encoded relocations against a direct link at a guest heap address.
    heap_base = 0x09501238
    check, check_mem, check_elf = link_at(heap_base)
    relocated = bytearray(raw)
    for index in relocs:
        offset = index * WORD.size
        WORD.pack_into(relocated, offset, heap_base + WORD.unpack_from(raw, offset)[0])
    if relocated != check or memory != check_mem:
        raise ValueError(
            "RVX relocations differ from a direct link in guest heap range"
        )
    trailer = raw + struct.pack(f"<{len(relocs)}H", *relocs)
    h = 2166136261
    for byte in trailer:
        h = ((h ^ byte) * 16777619) & 0xFFFFFFFF
    runtimes = {0: raw_elf, mirror_base: mirror_elf, heap_base: check_elf}
    modules = [
        (name, link_overlay(name, obj, names, runtimes, memory, h, out, prefix))
        for name, obj, names in overlays
    ] + [
        (
            name,
            link_overlay(
                name, obj, names, runtimes, memory, h, out, prefix, "rvx_library"
            ),
        )
        for name, obj, names, _ in libraries
    ]
    return trailer, struct.pack("<4I", len(raw), memory, len(relocs), h), modules


def compile_library(folder, out, source, directory, prefix, defines):
    """Compile a core library (core/runtime/loader/library.c), the units of `folder`
    optimized as one, into one object with its export table: the functions it
    defines that rvx-sdk/core.toml lists, which may be none. Returns its name,
    the object, the symbols it needs from the runtime and its exports."""
    (out / "overlays").mkdir(exist_ok=True)
    code = out / "overlays" / f"{folder.name}-code.o"
    run(
        [
            prefix + "gcc",
            *FLAGS,
            *LIBRARY_CFLAGS,
            "-mthumb",
            "-mlong-calls",
            "-nostdlib",
            "-r",
            "-flinker-output=nolto-rel",
            *(
                compile_overlay(
                    path, out, source, directory, prefix, defines, folder.name
                )[1]
                for path in sorted(folder.glob("*.c"))
            ),
            "-o",
            code,
        ],
        out,
    )
    units = [code]

    def symbols(flag, objects):
        listing = subprocess.check_output(
            [prefix + "nm", flag, *map(str, objects)], text=True
        )
        return {
            line.split()[-1]
            for line in listing.splitlines()
            if line.strip() and not line.endswith(":")
        }

    core = rvx_exports.names("core")
    exports = sorted(
        (name for name in symbols("--defined-only", units) if name in core),
        key=rvx_exports.manifest.fnv1a,
    )
    table = [".syntax unified", ".section .rodata", ".balign 4"]
    table += [".global rvx_library_exports", "rvx_library_exports:"]
    for name in exports:
        table.append(f".word {rvx_exports.manifest.fnv1a(name):#010x}, {name}")
    table.append(".word 0, 0")
    (out / "overlays" / f"{folder.name}-exports.S").write_text("\n".join(table) + "\n")
    obj = out / "overlays" / f"{folder.name}.o"
    run(
        [
            prefix + "gcc",
            *FLAGS,
            "-nostdlib",
            "-r",
            f"overlays/{folder.name}-exports.S",
            *units,
            "-o",
            obj,
        ],
        out,
    )
    return folder.name, obj, sorted(symbols("-u", [obj])), exports


def compile_overlay(path, out, source, directory, prefix, defines, library=None):
    """Compile a core overlay (core/runtime/loader/overlay.c) without LTO, every call
    out of it long, and list the symbols it needs from the runtime. A unit of
    core library `library` compiles for LTO with the library's other units
    and lists nothing."""
    (out / "overlays").mkdir(exist_ok=True)
    stem = f"{library}-{path.stem}" if library else path.stem
    obj = out / "overlays" / f"{stem}.o"
    run(
        [
            prefix + "gcc",
            *FLAGS,
            *(LIBRARY_CFLAGS if library else ()),
            *defines,
            "-mthumb",
            "-mlong-calls",
            "-std=c99",
            *include_flags(source, directory),
            "-c",
            path,
            "-o",
            obj,
        ],
        out,
    )
    if library:
        return path.stem, obj, []
    listing = subprocess.check_output([prefix + "nm", "-u", str(obj)], text=True)
    names = [line.split()[-1] for line in listing.splitlines() if line.strip()]
    return path.stem, obj, names


def global_symbols(elf, prefix):
    """The global symbols of an ELF by name."""
    listing = subprocess.check_output([prefix + "readelf", "-sW", str(elf)], text=True)
    symbols = {}
    for line in listing.splitlines():
        parts = line.split()
        if len(parts) == 8 and parts[4] == "GLOBAL" and parts[6] != "UND":
            symbols[parts[7]] = int(parts[1], 16)
    return symbols


def link_overlay(
    name,
    obj,
    names,
    runtimes,
    runtime_memory,
    runtime_hash,
    out,
    prefix,
    descriptor="rvx_overlay",
):
    """The overlay or core library as a module for the asset trailer: a header (magic RVOV,
    the runtime's hash, stored bytes, bytes in memory, the counts of its own and of the runtime's
    relocations), the image with the descriptor first, then the 16-bit word
    offsets that add the overlay's base, then those that add the runtime's."""

    def link(base, runtime):
        symbols = global_symbols(runtimes[runtime], prefix)
        missing = [n for n in names if n not in symbols]
        if missing:
            raise ValueError(
                f"Overlay {name} needs {', '.join(missing)} from the runtime"
            )
        tag = f"{name}-{base:x}-{runtime:x}"
        script = (
            "".join(f"{n} = {symbols[n]:#x};\n" for n in names)
            + f"""
SECTIONS {{
    . = {base:#x};
    .image : {{ KEEP(*(.rvx.overlay)) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); }}
    __overlay_stored = .;
    .bss (NOLOAD) : {{ *(.bss*) *(COMMON) . = ALIGN(4); }}
    __overlay_end = .;
    /DISCARD/ : {{ *(.comment) *(.ARM.attributes) *(.ARM.exidx*) *(.ARM.extab*) }}
}}
"""
        )
        (out / "overlays" / f"{tag}.lds").write_text(script)
        run(
            [
                prefix + "gcc",
                "-mcpu=arm926ej-s",
                "-mthumb-interwork",
                "-nostdlib",
                f"-Wl,-T,overlays/{tag}.lds",
                obj,
                "-o",
                f"overlays/{tag}.elf",
            ],
            out,
        )
        run(
            [
                prefix + "objcopy",
                "-O",
                "binary",
                f"overlays/{tag}.elf",
                f"overlays/{tag}.bin",
            ],
            out,
        )
        syms = read(out / "overlays" / f"{tag}.elf", prefix)
        if require(syms, descriptor) != base:
            raise ValueError(f"Overlay {name} does not start with its descriptor")
        stored = require(syms, "__overlay_stored") - base
        data = (out / "overlays" / f"{tag}.bin").read_bytes()[:stored]
        return data, require(syms, "__overlay_end") - base

    raw, memory = link(0, 0)
    moved, _ = link(0x10000, 0)
    runtime, _ = link(0, 0x10000)
    own = relocation_words(raw, moved, 0x10000, memory)
    outside = relocation_words(raw, runtime, 0x10000, runtime_memory)
    if set(own) & set(outside):
        raise ValueError(f"Overlay {name} has a word that moves with both bases")
    # Check both lists against a direct link at guest heap addresses.
    heap_base, runtime_base = 0x0A400D40, max(runtimes)
    check, _ = link(heap_base, runtime_base)
    relocated = bytearray(raw)
    for index in own:
        WORD.pack_into(
            relocated, index * 4, heap_base + WORD.unpack_from(raw, index * 4)[0]
        )
    for index in outside:
        WORD.pack_into(
            relocated, index * 4, runtime_base + WORD.unpack_from(raw, index * 4)[0]
        )
    if relocated != check:
        raise ValueError(f"Overlay {name} relocations differ from a direct link")
    if memory > 0x10000:
        raise ValueError(f"Overlay {name} takes {memory} bytes, over 64 KiB")
    return (
        struct.pack(
            "<6I", 0x564F5652, runtime_hash, len(raw), memory, len(own), len(outside)
        )
        + raw
        + struct.pack(f"<{len(own)}H", *own)
        + struct.pack(f"<{len(outside)}H", *outside)
    )
