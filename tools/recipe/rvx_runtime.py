# SPDX-License-Identifier: GPL-3.0-only
"""Link the builtin RVX host independently of its guest heap address."""

import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor

from . import rvx_exports, rvx_sites
from .symbols import read, require
from .toolchain import FLAGS, run

RUNTIME_CFLAGS = ("-flto", "-fno-inline-functions-called-once")
# libgcc's switch helpers are reached by a short call, which a module outside
# the runtime cannot make.
MODULE_CFLAGS = (*RUNTIME_CFLAGS, "-fno-jump-tables")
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


def check_boot_references(raw, moved, symbols, kept):
    """`moved` is the image with its boot part (RVX_BOOT, core/runtime/internal.h)
    further on. In the part that stays only rvx_boot, which runs the boot
    part, may differ."""
    names = sorted(
        (address & ~1, name)
        for name, address in symbols.items()
        if address is not None and name[0] != "$"
    )
    start = symbols["rvx_boot"] & ~1
    end = min(address for address, _ in names if address > start)
    for offset in range(0, kept, 2):
        if raw[offset : offset + 2] != moved[offset : offset + 2] and not (
            start <= offset < end
        ):
            name = max(item for item in names if item[0] <= offset)[1]
            raise ValueError(f"{name} refers to code the boot frees ({offset:#x})")


def runtime_sources(source):
    """The C files of the runtime by file name, then the SDK's sources, without
    the overlays and core libraries."""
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
    sdk = source.parent / "rvx-sdk"
    sources += [sdk / "rv_libc.c", sdk / "rv_memory.S"]
    names = [path.name for path in sources]
    if len(set(names)) != len(names):
        raise ValueError("Two runtime files have the same name")
    return sources


def module_folders(source, kind):
    """The folders of the core's "overlays" or "libraries", one per module."""
    return sorted(p for p in (source / "runtime" / kind).glob("*") if p.is_dir())


def module_sources(source):
    """The C files of the core overlays and core libraries."""
    return [
        path
        for kind in ("overlays", "libraries")
        for folder in module_folders(source, kind)
        for path in sorted(folder.glob("*.c"))
    ]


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
                lambda folder: compile_module(
                    folder, out, source, directory, prefix, defines, library=True
                ),
                module_folders(source, "libraries"),
            )
        )
    taken = {folder.name for folder in module_folders(source, "overlays")}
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
    rvx_sites.write(source, directory)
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
                    [
                        "-fno-tree-loop-distribute-patterns",
                        # Extensions with a translation number their arguments.
                        "-DRV_FORMAT_POSITIONAL",
                    ]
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
                lambda folder: compile_module(
                    folder, out, source, directory, prefix, defines, library=False
                ),
                module_folders(source, "overlays"),
            )
        )
    # LTO keeps a symbol an overlay or a library names global under its own
    # name.
    needed = sorted({name for _, _, names, _ in overlays + libraries for name in names})

    # Keep the fixed firmware addresses in local veneers so the compiler
    # can use normal relative calls within the loadable code.
    functions = [
        "__aeabi_idiv",
        "__aeabi_idivmod",
        "__aeabi_uidiv",
        "__aeabi_uidivmod",
        "reprise_store_get",
        "reprise_store_set",
        "reprise_store_flush",
        "reprise_records_load",
        "reprise_records_save",
        "reprise_restart_device",
        "reprise_wheel_poll",
        "reprise_recovery_release",
        "reprise_recovery_interface",
        "reprise_recovery_valid",
        "reprise_hash",
        "rvx_next",
        "rvx_lock",
        "rvx_unlock",
        "rvx_sync",
        "rvx_write",
    ]
    assembly = [".syntax unified", ".cpu arm926ej-s", ".arm", ".text", ".balign 4"]
    for name in functions:
        assembly.extend(
            [
                f".global {name}",
                f".type {name},%function",
                f"{name}:",
                "ldr pc,[pc,#-4]",
                f".word {require(resident, name):#x}",
            ]
        )
    # GCC can request either the AEABI or the libgcc name before LTO completes.
    # Handlers in extensions reach the resident function through its export.
    aliases = [
        ("__divsi3", "__aeabi_idiv"),
        ("__udivsi3", "__aeabi_uidiv"),
        ("rv_hook_next", "rvx_next"),
    ]
    for alias, target in aliases:
        assembly.extend([f".global {alias}", f".set {alias}, {target}"])
    (out / "imports.S").write_text("\n".join(assembly) + "\n")
    run([prefix + "gcc", *FLAGS, "-c", "imports.S", "-o", "imports.o"], out)
    absolute = [
        "__rvx_reserved_start",
        "__rvx_reserved_end",
        "rvx_vectors",
        "rvx_pool_jumps",
        "rvx_insert_vector",
        "rvx_insert_slot",
        "rvx_chains",
        "rvx_trailer",
        "rvx_running",
        "reprise_sleep_count",
        "reprise_pager_abort",
        "__payload_limit",
        "__payload_start",
    ]
    layout = (
        "\n".join(f"{n} = {require(resident, n):#x};" for n in absolute)
        + """
SECTIONS {
    . = RVX_BASE;
    .image : { KEEP(*(.rvx.exports)) *(.text*) *(.rodata*) __rvx_data_start = .; *(.data*) __rvx_data_end = .; . = ALIGN(4);
        *(.bss*) *(COMMON) . = ALIGN(8); }
    /* RVX_BOOT (core/runtime/internal.h). An output section of its own keeps the
     * linker's stubs for the code above out of it. */
    __rvx_boot_start = .;
    . += RVX_BOOT_GAP;
    .boot : { *(.rvx.boot.text) *(.glue_7*) *(.rvx.boot.rodata) *(.rvx.boot.data) . = ALIGN(4); }
    __runtime_end = .;
    /DISCARD/ : { *(.comment) *(.ARM.attributes) *(.ARM.exidx*) *(.ARM.extab*) }
}
"""
    )
    (out / "image.lds").write_text(layout)

    def link_at(base, gap=0):
        name = f"link-{base:x}" + (f"-{gap:x}" if gap else "")
        run(
            [
                prefix + "gcc",
                "-mcpu=arm926ej-s",
                "-mthumb-interwork",
                *RUNTIME_CFLAGS,
                "-nostdlib",
                "-Wl,--use-blx",
                "-Wl,-u,memset",
                *(f"-Wl,-u,{name}" for name in needed),
                f"-Wl,--defsym,RVX_BASE={base}",
                f"-Wl,--defsym,RVX_BOOT_GAP={gap}",
                "-Wl,-T,image.lds",
                f"-Wl,--just-symbols={source.parent / 'rvx-sdk/osos-2.0.5.ld'}",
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

    kept = require(read(raw_elf, prefix), "__rvx_boot_start")
    check_boot_references(raw, link_at(0, gap=0x1000)[0], read(raw_elf, prefix), kept)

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
        (name, link_overlay(name, obj, names, runtimes, memory, kept, h, out, prefix))
        for name, obj, names, _ in overlays
    ] + [
        (
            name,
            link_overlay(
                name,
                obj,
                names,
                runtimes,
                memory,
                kept,
                h,
                out,
                prefix,
                "rvx_library",
            ),
        )
        for name, obj, names, _ in libraries
    ]
    return trailer, struct.pack("<4I", len(raw), memory, len(relocs), h), modules


def compile_module(folder, out, source, directory, prefix, defines, library):
    """Compile a core overlay (core/runtime/loader/overlay.c) or a core library
    (core/runtime/loader/library.c), the units of `folder` optimized as one, into
    one object with every call out of it long. A library's object holds its
    export table: the functions it defines that rvx-sdk/core.toml lists, which
    may be none. Returns its name, the object, the symbols it needs from the
    runtime and its exports."""
    name = folder.name
    (out / "overlays").mkdir(exist_ok=True)

    def compile_unit(path):
        obj = out / "overlays" / f"{name}-{path.stem}-unit.o"
        run(
            [
                prefix + "gcc",
                *FLAGS,
                *MODULE_CFLAGS,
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
        return obj

    obj = code = out / "overlays" / f"{name}-code.o"
    run(
        [
            prefix + "gcc",
            *FLAGS,
            *MODULE_CFLAGS,
            "-mthumb",
            "-mlong-calls",
            "-nostdlib",
            "-r",
            "-flinker-output=nolto-rel",
            *(compile_unit(path) for path in sorted(folder.glob("*.c"))),
            "-o",
            code,
        ],
        out,
    )

    def symbols(flag, obj):
        listing = subprocess.check_output([prefix + "nm", flag, str(obj)], text=True)
        return {line.split()[-1] for line in listing.splitlines() if line.strip()}

    exports = []
    if library:
        core = rvx_exports.names("core")
        exports = sorted(
            (name for name in symbols("--defined-only", code) if name in core),
            key=rvx_exports.manifest.fnv1a,
        )
        table = [".syntax unified", ".section .rodata", ".balign 4"]
        table += [".global rvx_library_exports", "rvx_library_exports:"]
        for export in exports:
            table.append(f".word {rvx_exports.manifest.fnv1a(export):#010x}, {export}")
        table.append(".word 0, 0")
        assembly = f"overlays/{name}-exports.S"
        (out / assembly).write_text("\n".join(table) + "\n")
        obj = out / "overlays" / f"{name}.o"
        run(
            [prefix + "gcc", *FLAGS, "-nostdlib", "-r", assembly, code, "-o", obj],
            out,
        )
    return name, obj, sorted(symbols("-u", obj)), exports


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
    runtime_kept,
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
    if any(WORD.unpack_from(raw, i * 4)[0] >= runtime_kept for i in outside):
        raise ValueError(f"Overlay {name} refers to code the boot frees")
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
