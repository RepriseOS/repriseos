#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""rvx-pack: build an extension's one .rvx file from its manifest.toml, module
ELFs and assets.

    rvx-pack hello.rvx manifest.toml main.elf editor.elf --api 3.0 \
        --firmware 0x660eb6ff --library ../dsp/manifest.toml

The ELFs come in the manifest's module order, main first. Each is linked at
address 0 with the SDK linker script and --emit-relocs, so the R_ARM_ABS32
entries survive; text, rodata, data and bss form one segment. Asset files are
relative to manifest.toml.

--library names a library manifest the modules import from. rv.mk always
passes the core's core.toml, then the manifest of each library the extension
lists. A word that names one of their exports (linked as 0 from the imports
script) becomes an import the core fills in with the export's address. A
library's own exports come from its ELF symbol table. The file layout and the lz codec are in the
core's loader/rvx.h. Ships in the SDK tarball with manifest.py, manifest_lists.py, bitmap.py,
translations.py, credits.py and licences/ beside it.

translations/en.toml beside manifest.toml names the texts the modules show by
id (translations.py); translations/<tag>.toml translate them. The packer adds
one text pool entry per language, English included.

credits.toml beside manifest.toml gives the Notice page as entry `notice` and
the Licence page as entry `license` (credits.py). Both are data, never
preloaded, and compressed when that makes them smaller.
"""

import argparse
import json
import re
import struct
import subprocess
import sys
from pathlib import Path

import bitmap
import credits
import descriptor
import manifest
import manifest_lists
import tomllib
import translations

MAGIC = 0x30585652  # RVX0
FORMAT = 1
HEADER = struct.Struct("<7I")
ENTRY = struct.Struct("<IBBBBIII")
MODULE = struct.Struct("<7I")
# Image offset, library id hash, name hash. The offset is a multiple of 4. Bit 0
# marks a weak import, which stays 0 when the core finds nothing.
IMPORT = struct.Struct("<3I")
WEAK = 1
EXPORT = struct.Struct("<2I")  # name hash, image offset with the Thumb bit
HEADER_FIELDS = (
    "magic",
    "format",
    "api",
    "firmware",
    "manifest",
    "entries",
    "body_hash",
)
ENTRY_FIELDS = (
    "name",
    "kind",
    "codec",
    "preload",
    "reserved",
    "offset",
    "stored",
    "bytes",
)
MODULE_FIELDS = ("text", "data", "bss", "relocations", "entry", "imports", "exports")
KIND_MODULE, KIND_DATA, KIND_BITMAP, KIND_TRANSLATIONS = 0, 1, 2, 3
KINDS = ("module", "data", "bitmap", "translations")
PRELOAD = manifest.PRELOAD
RAW, LZ = 0, 1
WINDOW = 4096
MIN_MATCH = 3
CHAIN = 512  # earlier positions tried per match search
LONG_MATCH = 273  # a match this long ends the search for a longer one
SYMBOLS = ("__data_start", "__data_end", "__bss_end", "rv_module_entry")
# Around the section RV_DESCRIPTOR places the descriptor in (rvx.lds).
DESCRIPTOR = ("__rv_descriptor_start", "__rv_descriptor_end")
RELOCATION_SECTIONS = {
    ".rel.text",
    ".rel.rodata",
    ".rel.data",
    ".rela.text",
    ".rela.rodata",
    ".rela.data",
}
# Position-independent by construction; nothing to fix up at load time.
RELATIVE_RELOCATIONS = {
    "R_ARM_CALL",
    "R_ARM_JUMP24",
    "R_ARM_THM_CALL",
    "R_ARM_THM_JUMP24",
    "R_ARM_THM_JUMP11",
    "R_ARM_THM_JUMP8",
    "R_ARM_PREL31",
    "R_ARM_NONE",
    "R_ARM_V4BX",  # marks a bx for ARMv4 linkers; libgcc's division helpers carry it
}


def fnv1a(data):
    """FNV-1a: catalog names (the core hashes them the same way) and the
    header's body hash, which the core compares to tell a replaced file from
    the one it loaded."""
    value = 2166136261
    for byte in data:
        value = (value ^ byte) * 16777619 & 0xFFFFFFFF
    return value


def padded(data):
    return data + bytes(-len(data) % 4)


def lz_matches(data):
    """(length, distance) of the longest match at each position, or (0, 0)."""
    heads = {}
    matches = []
    length = distance = 0
    for i in range(len(data)):
        limit = len(data) - i
        # The match before goes on here, one byte shorter.
        length = max(length - 1, 0)
        if length < MIN_MATCH:
            length = distance = 0
        chain = heads.setdefault(data[i : i + MIN_MATCH], [])
        if limit >= MIN_MATCH:
            if length < LONG_MATCH:
                for j in reversed(chain[-CHAIN:]):
                    if i - j > WINDOW or length == limit:
                        break
                    if data[j + length] != data[i + length]:
                        continue
                    found = MIN_MATCH
                    while found < limit and data[j + found] == data[i + found]:
                        found += 1
                    if found > length:
                        length, distance = found, i - j
            chain.append(i)
        matches.append((length, distance))
    return matches


def lz_encode(data):
    """The shortest lz stream of these matches for `data`."""
    matches = lz_matches(data)
    # Bits from each position to the end: a literal takes 9, a match 17 and 8
    # for each further length byte.
    bits = [0] * (len(data) + 1)
    lengths = [1] * len(data)
    for i in range(len(data) - 1, -1, -1):
        bits[i] = bits[i + 1] + 9
        longest = matches[i][0]
        for length in (*range(MIN_MATCH, min(longest, LONG_MATCH) + 1), longest):
            if length < MIN_MATCH:
                continue
            cost = 17 + bits[i + length]
            if length >= MIN_MATCH + 15:
                cost += 8 * ((length - MIN_MATCH - 15) // 255 + 1)
            if cost < bits[i]:
                bits[i], lengths[i] = cost, length
    items = []
    i = 0
    while i < len(data):
        length, distance = lengths[i], matches[i][1]
        if length == 1:
            items.append(bytes((data[i],)))
        else:
            extra = length - MIN_MATCH
            nibble = min(extra, 15)
            match = bytes((nibble << 4 | (distance - 1) >> 8, (distance - 1) & 0xFF))
            if nibble == 15:
                extra -= 15
                match += b"\xff" * (extra // 255) + bytes((extra % 255,))
            items.append(match)
        i += length
    out = bytearray()
    for group in range(0, len(items), 8):
        chunk = items[group : group + 8]
        out.append(sum(1 << bit for bit, item in enumerate(chunk) if len(item) > 1))
        for item in chunk:
            out += item
    return bytes(out)


def lz_decode(stream, size):
    """`size` bytes decoded from an lz stream, which must end exactly there."""
    out = bytearray()
    at = 0
    try:
        while len(out) < size:
            flags = stream[at]
            at += 1
            for bit in range(8):
                if len(out) == size:
                    break
                if not flags >> bit & 1:
                    out.append(stream[at])
                    at += 1
                    continue
                high, low = stream[at], stream[at + 1]
                at += 2
                length = (high >> 4) + MIN_MATCH
                distance = ((high & 15) << 8 | low) + 1
                if high >> 4 == 15:
                    while True:
                        more = stream[at]
                        at += 1
                        length += more
                        if more != 255:
                            break
                if distance > len(out) or len(out) + length > size:
                    raise ValueError("lz match outside the output")
                for _ in range(length):
                    out.append(out[-distance])
    except IndexError:
        raise ValueError("lz stream ends early") from None
    if at != len(stream):
        raise ValueError("lz stream continues past its output")
    return bytes(out)


def run(command):
    return subprocess.check_output([str(c) for c in command], text=True)


def symbols(prefix, elf):
    values = {}
    for line in run([prefix + "readelf", "-sW", elf]).splitlines():
        parts = line.split()
        if len(parts) == 8 and parts[0].rstrip(":").isdigit() and parts[6] != "UND":
            values[parts[7]] = int(parts[1], 16)
    return values


def absolute_symbols(symbol_table):
    """Names of SHN_ABS symbols in `readelf -sW` output: the firmware's, from
    --just-symbols, and library exports the imports script defines as 0. Words
    that point at them stay as linked."""
    names = set()
    for line in symbol_table.splitlines():
        parts = line.split()
        if len(parts) == 8 and parts[0].rstrip(":").isdigit() and parts[6] == "ABS":
            names.add(parts[7])
    return names


def undefined_symbols(symbol_table):
    """Names of undefined symbols in `readelf -sW` output: weak references the
    link left unresolved."""
    names = set()
    for line in symbol_table.splitlines():
        parts = line.split()
        if len(parts) == 8 and parts[0].rstrip(":").isdigit() and parts[6] == "UND":
            names.add(parts[7])
    return names


def relocation_tables(relocation_table, absolute, imported=None, undefined=()):
    """The R_ARM_ABS32 words in `readelf -rW` output, sorted into the offsets
    the loader moves with the image and the imports it fills in: (offset,
    library id, name) for a word naming a symbol in `imported`, which maps an
    export name to its library's id. Words naming any other absolute symbol
    are firmware addresses and stay as linked; one linked as 0 is an export
    of a library the build did not name. A word naming an `undefined` symbol
    would point into the image once moved. A relative relocation naming an
    export is a short call, which cannot reach a library."""
    offsets = []
    imports = []
    imported = imported or {}
    section = None
    for line in relocation_table.splitlines():
        match = re.match(r"Relocation section '(\S+)'", line)
        if match:
            section = match.group(1)
            continue
        parts = line.split()
        if len(parts) < 3 or not re.fullmatch(r"[0-9a-f]+", parts[0]):
            continue
        if section not in RELOCATION_SECTIONS:
            if section.startswith((".rel.debug", ".rela.debug")):
                continue
            raise ValueError(
                f"relocations in {section}, which the loader does not apply"
            )
        kind = parts[2]
        name = parts[4] if len(parts) >= 5 else None
        if kind != "R_ARM_ABS32" and (
            name in imported or (name in absolute and int(parts[3], 16) == 0)
        ):
            raise ValueError(
                f"{name} is called with a short call; declare it without RV_MODULE_CALL"
            )
        if kind == "R_ARM_ABS32":
            if name in imported:
                imports.append((int(parts[0], 16), imported[name], name))
            elif name in undefined:
                raise ValueError(
                    f"{name} is undefined; a weak function must come from a library "
                    "passed with --library"
                )
            elif name not in absolute:
                offsets.append(int(parts[0], 16))
            elif int(parts[3], 16) == 0:
                raise ValueError(
                    f"{name} is linked as 0 and no library passed with --library exports it"
                )
        elif kind not in RELATIVE_RELOCATIONS:
            raise ValueError(f"unsupported relocation {kind} at {parts[0]}")
        elif name in absolute and kind not in ("R_ARM_NONE", "R_ARM_V4BX"):
            raise ValueError(
                f"{name} is reached with {kind}, which only holds for the address the "
                "module is linked at; call firmware functions with a long call"
            )
    return sorted(set(offsets)), sorted(set(imports))


def abs32_offsets(relocation_table, absolute):
    """The offsets of relocation_tables for a module that imports nothing."""
    return relocation_tables(relocation_table, absolute)[0]


def relocations(prefix, elf, imported=None):
    symbol_table = run([prefix + "readelf", "-sW", elf])
    return relocation_tables(
        run([prefix + "readelf", "-rW", elf]),
        absolute_symbols(symbol_table),
        imported,
        undefined_symbols(symbol_table),
    )


def module_image(values, image, offsets, imports=(), exports=(), weak=()):
    """The payload of one module: struct rvx_module, text and data, then the
    relocation, import and export tables. `values` are its symbols, `image`
    the raw binary from address 0, `imports` (offset, library id, name)
    triples of words linked as 0 that the core points at the library's
    function, `exports` the names of its own functions a library offers, `weak`
    the imports that may stay 0."""
    for name in SYMBOLS:
        if name not in values:
            raise ValueError(f"missing symbol {name}")
    data_start, data_end, bss_end, entry = (values[n] for n in SYMBOLS)
    if (
        not 0 <= data_start <= data_end <= bss_end
        or data_start % 4
        or data_end % 4
        or bss_end % 4
    ):
        raise ValueError("segment layout is not text, data, bss in order")
    if (entry & ~1) >= data_start:
        raise ValueError(f"entry outside text: {entry:#x}")
    if entry & 3 == 2:
        raise ValueError(f"ARM entry not word-aligned: {entry:#x}")
    for offset in offsets:
        if offset % 4 or offset > data_end - 4:
            raise ValueError(f"relocation outside image: {offset:#x}")
    body = bytes(image).ljust(data_end, b"\0")[:data_end]
    for offset in offsets:
        if struct.unpack_from("<I", body, offset)[0] > bss_end:
            raise ValueError(f"relocated word at {offset:#x} points past the bss")
    import_table = []
    for offset, library, name in imports:
        if offset % 4 or offset > data_end - 4:
            raise ValueError(f"import {name} outside image: {offset:#x}")
        if values.get(name, 0):  # the imports script defines it as 0
            raise ValueError(f"{name} is imported from {library} but defined here")
        if struct.unpack_from("<I", body, offset)[0]:
            raise ValueError(f"import {name} at {offset:#x} is not linked as 0")
        import_table.append(
            IMPORT.pack(
                offset | (WEAK if name in weak else 0),
                fnv1a(library.encode()),
                fnv1a(name.encode()),
            )
        )
    export_table = []
    for name in exports:
        if name not in values:
            raise ValueError(f"export {name} is not defined")
        if (values[name] & ~1) >= data_start:
            raise ValueError(f"export {name} is not a function: {values[name]:#x}")
        export_table.append(EXPORT.pack(fnv1a(name.encode()), values[name]))
    fields = (
        data_start,
        data_end - data_start,
        bss_end - data_end,
        len(offsets),
        entry,
        len(imports),
        len(exports),
    )
    return (
        MODULE.pack(*fields)
        + body
        + b"".join(struct.pack("<I", o) for o in offsets)
        + b"".join(import_table)
        + b"".join(export_table)
    )


def asset_payload(path, role=None):
    """Kind and bytes of an asset file: a .png becomes a bitmap, checked as the
    manifest `kind` `role` (icon, picture, badge or indicator); the rest is
    data."""
    data = Path(path).read_bytes()
    if Path(path).suffix.lower() == ".png":
        return KIND_BITMAP, bitmap.png_to_bmap(data, role)
    return KIND_DATA, data


def manifest_modules(compiled):
    """The module count of a compiled manifest, after checking its header."""
    if len(compiled) < manifest.HEADER.size or struct.unpack_from("<II", compiled) != (
        manifest.MAGIC,
        manifest.VERSION,
    ):
        raise ValueError(f"not a version {manifest.VERSION} manifest")
    return manifest.HEADER.unpack_from(compiled)[4]


def manifest_module_classes(compiled):
    """The preload class of each module of a compiled manifest, in its order."""
    count, sites = struct.unpack_from("<II", compiled, 16)
    table = manifest.HEADER.size + sites * manifest.SITE.size
    return [
        manifest.MODULE.unpack_from(compiled, table + i * manifest.MODULE.size)[4]
        for i in range(count)
    ]


def pack_extension(compiled, modules, assets, api, firmware):
    """The .rvx bytes and its entries in catalog order. `modules` are
    (name, payload) pairs in manifest order; `assets` are dictionaries with
    name, kind, data, preload (a PRELOAD name) and compress."""
    if len(modules) != manifest_modules(compiled):
        raise ValueError(
            f"the manifest lists {manifest_modules(compiled)} modules, got {len(modules)}"
        )
    entries = [
        {
            "name": name,
            "kind": KIND_MODULE,
            "codec": RAW,
            "stored": payload,
            "bytes": len(payload),
            "preload": PRELOAD.index("always"),
        }
        for name, payload in modules
    ]
    for asset in sorted(assets, key=lambda a: PRELOAD.index(a["preload"])):
        data, codec = asset["data"], RAW
        if asset["compress"]:
            packed = lz_encode(data)
            if len(packed) < len(data):
                data, codec = packed, LZ
        entries.append(
            {
                "name": asset["name"],
                "kind": asset["kind"],
                "codec": codec,
                "stored": data,
                "bytes": len(asset["data"]),
                "preload": PRELOAD.index(asset["preload"]),
            }
        )
    seen = {}
    for entry in entries:
        other = seen.setdefault(fnv1a(entry["name"].encode()), entry)
        if other is not entry:
            raise ValueError(
                f"{entry['name']!r} and {other['name']!r} have the same catalog name"
            )
    count = len(modules)
    preloaded = sum(a["preload"] != "never" for a in assets)
    # Payloads in load order: main, the assets that may be preloaded with it,
    # the modules that may be kept with it, the other modules, the other assets.
    classes = manifest_module_classes(compiled)
    kept = [i for i in range(1, count) if classes[i] != PRELOAD.index("never")]
    order = [
        0,
        *range(count, count + preloaded),
        *kept,
        *(i for i in range(1, count) if i not in kept),
        *range(count + preloaded, len(entries)),
    ]
    offset = HEADER.size + len(padded(compiled)) + len(entries) * ENTRY.size
    for index in order:
        entries[index]["offset"] = offset
        offset += len(padded(entries[index]["stored"]))
    catalog = b"".join(
        ENTRY.pack(
            fnv1a(e["name"].encode()),
            e["kind"],
            e["codec"],
            e["preload"],
            0,
            e["offset"],
            len(e["stored"]),
            e["bytes"],
        )
        for e in entries
    )
    payloads = b"".join(padded(entries[index]["stored"]) for index in order)
    body = padded(compiled) + catalog + payloads
    header = HEADER.pack(
        MAGIC,
        FORMAT,
        api,
        firmware,
        len(compiled),
        len(entries),
        fnv1a(body),
    )
    return header + body, entries


def unpack(data):
    """Header and catalog of a .rvx, checked as the core checks them; module
    entries carry their struct rvx_module fields."""
    if len(data) < HEADER.size:
        raise ValueError("short header")
    header = dict(zip(HEADER_FIELDS, HEADER.unpack_from(data)))
    if header["magic"] != MAGIC or header["format"] != FORMAT:
        raise ValueError(f"not an rvx format {FORMAT} file")
    compiled = data[HEADER.size : HEADER.size + header["manifest"]]
    count = manifest_modules(compiled)
    at = HEADER.size + ((header["manifest"] + 3) & ~3)
    end = at + header["entries"] * ENTRY.size
    if header["entries"] < count:
        raise ValueError("catalog does not hold the manifest's modules")
    if end > len(data):
        raise ValueError("catalog past the end of the file")
    entries = []
    for index in range(header["entries"]):
        entry = dict(
            zip(ENTRY_FIELDS, ENTRY.unpack_from(data, at + index * ENTRY.size))
        )
        if (entry["kind"] == KIND_MODULE) != (index < count) or entry[
            "kind"
        ] > KIND_TRANSLATIONS:
            raise ValueError(f"entry {index} has the wrong kind")
        if entry["kind"] == KIND_TRANSLATIONS and (
            entry["preload"] != PRELOAD.index("never") or entry["codec"] != RAW
        ):
            raise ValueError(f"entry {index} holds a text pool that is not raw on disk")
        if (
            entry["codec"] > LZ
            or entry["codec"] == RAW
            and entry["stored"] != entry["bytes"]
        ):
            raise ValueError(f"entry {index} has a bad codec")
        if (
            entry["offset"] % 4
            or entry["offset"] < end
            or entry["offset"] + entry["stored"] > len(data)
        ):
            raise ValueError(f"entry {index} payload outside the file")
        if index < count:
            if entry["codec"] != RAW or entry["stored"] < MODULE.size:
                raise ValueError(f"module {index} is not a raw module payload")
            module = dict(zip(MODULE_FIELDS, MODULE.unpack_from(data, entry["offset"])))
            if (
                MODULE.size
                + module["text"]
                + module["data"]
                + 4 * module["relocations"]
                + IMPORT.size * module["imports"]
                + EXPORT.size * module["exports"]
                != entry["stored"]
            ):
                raise ValueError(f"module {index} size differs from its header")
            entry.update(module)
        if index < count:
            if entry["preload"]:
                raise ValueError(f"module {index} has a preload class")
        elif entry["preload"] > PRELOAD.index("never") or (
            index > count and entry["preload"] < entries[-1]["preload"]
        ):
            raise ValueError(f"entry {index} has a preload class out of order")
        entries.append(entry)
    return header, entries


def payload(data, entry):
    """The decoded bytes of a catalog entry."""
    stored = data[entry["offset"] : entry["offset"] + entry["stored"]]
    return stored if entry["codec"] == RAW else lz_decode(stored, entry["bytes"])


def check_text_count(prefix, elf, catalog):
    """The module's __rv_text_count, from the translations.h it was compiled
    with, must be the pool's size: a module built against another en.toml
    would show the wrong texts."""
    count = symbols(prefix, elf).get(translations.COUNT_SYMBOL)
    if count is None:
        raise ValueError(
            f"{Path(elf).name} carries no {translations.COUNT_SYMBOL}; build it with the SDK's rv.mk"
        )
    if count != catalog.count:
        raise ValueError(
            f"{Path(elf).name} was built with {count} text ids, "
            f"{translations.FOLDER}/en.toml has {catalog.count}; rebuild it"
        )


def stale_literals(payload, catalog, folders=()):
    """The texts of en.toml a module's image holds as NUL-terminated literals:
    a callback returning "Off" where it should return rv_text. The content
    `folders` are names on disk and stay out."""
    fields = dict(zip(MODULE_FIELDS, MODULE.unpack_from(payload)))
    image = payload[MODULE.size : MODULE.size + fields["text"] + fields["data"]]
    return sorted(
        text
        for text in set(catalog.english.values()) - set(folders)
        if len(text) >= 3 and b"\0" + text.encode() + b"\0" in image
    )


def check_descriptor(values, image, name, pointers=()):
    """A module has at most one descriptor, defined with RV_DESCRIPTOR. Its first
    word is its size, so it fills its section alone. Returns the tables' module
    for descriptor.check."""
    start, end = (values.get(symbol, 0) for symbol in DESCRIPTOR)
    if (
        end != start
        and int.from_bytes(image[start : start + 4], "little") != end - start
    ):
        raise ValueError(f"{name} has more than one RV_DESCRIPTOR")
    return descriptor.Module(
        Path(name).stem,
        image,
        values.get("__data_start", 0),
        start if end != start else None,
        frozenset(pointers),
    )


def module_imports(prefix, elf, imported):
    """The names of the library functions the module calls."""
    return {name for _, _, name in relocations(prefix, elf, imported)[1]}


def read_module(prefix, elf, scratch, imported=None, exports=(), weak=()):
    values = symbols(prefix, elf)
    run([prefix + "objcopy", "-O", "binary", elf, scratch])
    image = scratch.read_bytes()
    scratch.unlink()
    offsets, imports = relocations(prefix, elf, imported)
    pointers = [*offsets, *(offset for offset, _, _ in imports)]
    tables = check_descriptor(values, image, Path(elf).name, pointers)
    return module_image(values, image, offsets, imports, exports, weak), tables


def imported_names(document, libraries):
    """Export name to library id over the library manifests a user packs
    against: the core, which every manifest imports from, and the libraries
    the manifest lists, required or optional."""
    required, optional = manifest.libraries(document)
    listed = required + optional + [manifest.CORE_LIBRARY_ID]
    imported = {}
    seen = set()
    for library in libraries:
        identifier = library.get("id")
        if identifier not in listed:
            raise ValueError(f"{document.get('id')} does not list {identifier}")
        if identifier in seen:
            raise ValueError(f"library {identifier} passed twice")
        seen.add(identifier)
        for name in manifest.exports(library):
            if imported.setdefault(name, identifier) != identifier:
                raise ValueError(
                    f"{name} is exported by {imported[name]} and {identifier}"
                )
    return imported


def costs(document, entries, imports):
    """What each module takes in memory once it is loaded and what it brings in, for
    tools/cost.py. `entries` is the checked catalog, `imports` per module the
    library of each function it calls."""
    modules = {}
    for module, entry, used in zip(document["module"], entries, imports):
        modules[module["name"]] = {
            "trigger": module.get("trigger", "always"),
            "preload": module.get("preload", "auto"),
            "image": entry["text"] + entry["data"] + entry["bss"],
            "text": entry["text"],
            "data": entry["data"],
            "bss": entry["bss"],
            "exports": EXPORT.size * entry["exports"],
            "relocations": entry["relocations"],
            "stored": entry["stored"],
            "imports": {
                library: sorted(n for n, owner in used.items() if owner == library)
                for library in sorted(set(used.values()))
            },
            "events": module.get("events", []),
        }
    required, optional = manifest.libraries(document)
    return {
        "id": document["id"],
        "library": manifest.is_library(document),
        "libraries": {"required": required, "optional": optional},
        "modules": modules,
        "always_assets": sum(
            e["bytes"]
            for e in entries
            if e["kind"] in (KIND_BITMAP, KIND_DATA)
            and e["preload"] == PRELOAD.index("always")
        ),
    }


def warnings(toml, document):
    if toml.resolve().parent.name not in ("", document.get("id")):
        yield f"directory is not named {document.get('id')}"
    for site in document.get("site", []):
        yield (
            f"raw site {site.get('name')} at {manifest.site_value(site.get('address', 0), 'SITE_'):#x};"
            " ask for a core site so others can share it"
        )


# What a project calls itself on a Notice page.
PROJECT = "RepriseOS"

# The SDK code every extension links. The packer adds it to the credits as a
# part, after the listed ones.
SDK_PART = {
    "name": "RVX SDK",
    "by": "lgreitis, RepriseOS contributors and RevolaOS contributors",
    "source": "github.com/RepriseOS/repriseos, rvx-sdk/",
    "used_for": "the runtime and helpers every extension links",
    "license": manifest.LICENSE,
    "copyright": ["2026 lgreitis, RepriseOS contributors and RevolaOS contributors"],
    "notice": (
        "bitmap.py, rv_canvas.c, rv_canvas.h, rv_audio.h and parts of rv_libc.c"
        " are adapted from the RepriseOS core by lgreitis."
    ),
}


def text_assets(document, folder):
    """The Notice and Licence pages of credits.toml in `folder` as
    never-preloaded data assets."""
    path = Path(folder) / manifest.CREDITS
    if not path.is_file():
        raise ValueError(
            f"{path}: missing; every extension credits its work there (docs/credits.md)"
        )
    notice, licence, _ = credits.render(
        path,
        kind="extension",
        name=document["name"],
        project=PROJECT,
        repository=document["repository"],
        fixed_license=manifest.LICENSE,
        extra_parts=[SDK_PART],
    )
    return [
        {
            "name": name,
            "kind": KIND_DATA,
            "data": data,
            "preload": "never",
            "compress": True,
        }
        for name, data in (
            (manifest.NOTICE_ENTRY, notice),
            (manifest.LICENSE_ENTRY, licence),
        )
    ]


def pack(prefix, out, toml, elves, api, firmware, libraries=(), cost=None):
    document = tomllib.loads(toml.read_text())
    compiled = manifest.compile_manifest(document)
    checked_assets = manifest.assets(document)
    wanted = manifest.api_word(document["api"])
    if api >= manifest.OLDEST_API and wanted < manifest.OLDEST_API:
        oldest = f"{manifest.OLDEST_API >> 16}.{manifest.OLDEST_API & 0xFFFF}"
        raise ValueError(
            f"the manifest asks for API {document['api']}, below the SDK's "
            f'layout floor; set api = "{oldest}" or newer'
        )
    if wanted >> 16 != api >> 16 or wanted > api:
        raise ValueError(
            f"the manifest asks for API {document['api']}, the SDK is "
            f"{api >> 16}.{api & 0xFFFF}"
        )
    catalog = translations.Catalog(
        toml.parent / translations.FOLDER, document["name"], document["description"]
    )
    for warning in [*warnings(toml, document), *catalog.warnings]:
        print(f"warning: {warning}", file=sys.stderr)
    names = [module["name"] for module in document["module"]]
    if [Path(elf).stem for elf in elves] != names:
        raise ValueError(
            f"the manifest's modules are {', '.join(names)}, in that order; got "
            + ", ".join(Path(elf).name for elf in elves)
        )
    texts = text_assets(document, toml.parent)
    library_documents = [tomllib.loads(path.read_text()) for path in libraries]
    if manifest.is_library(document):
        if any(d.get("id") != manifest.CORE_LIBRARY_ID for d in library_documents):
            raise ValueError("a library imports from the core alone")
        exports = manifest.exports(document)
    else:
        exports = ()
    imported = imported_names(document, library_documents)
    weak = manifest.weak_names(document, library_documents)
    scratch = out.with_suffix(".bin")
    modules = []
    described = []
    calls = []
    for name, elf in zip(names, elves):
        check_text_count(prefix, elf, catalog)
        image, tables = read_module(prefix, elf, scratch, imported, exports, weak)
        modules.append((name, image))
        described.append(tables)
        calls.append({n: imported[n] for n in module_imports(prefix, elf, imported)})
    descriptor.check(document["id"], described, document["module"])
    manifest_lists.check_capabilities(
        document, set().union(*calls), descriptor.binds(described[0])
    )
    folders = manifest.content_folders(document)
    for name, payload in modules:
        for text in stale_literals(payload, catalog, folders):
            print(
                f"warning: {name} holds the literal {text!r}, a text of "
                f"{translations.FOLDER}/en.toml; show it through rv_text",
                file=sys.stderr,
            )
    assets = []
    for asset in checked_assets:
        kind, data = asset_payload(toml.parent / asset["file"], asset["kind"])
        assets.append({**asset, "kind": kind, "data": data})
    for name, data in catalog.entries():
        assets.append(
            {
                "name": name,
                "kind": KIND_TRANSLATIONS,
                "data": data,
                "preload": "never",
                "compress": False,
            }
        )
    assets += texts
    packed, entries = pack_extension(compiled, modules, assets, api, firmware)
    checked_entries = unpack(packed)[1]
    classes = manifest_module_classes(compiled)
    out.write_bytes(packed)
    if cost:
        report = costs(document, checked_entries, calls)
        cost.write_text(json.dumps(report, indent=1, sort_keys=True) + "\n")
    for index, (entry, checked) in enumerate(zip(entries, checked_entries)):
        if checked["kind"] == KIND_MODULE:
            detail = (
                f"text {checked['text']}, data {checked['data']}, "
                f"bss {checked['bss']}, {checked['relocations']} relocations, "
                f"preload {PRELOAD[classes[index]]}"
            )
            if checked["imports"]:
                detail += f", {checked['imports']} imports from " + ", ".join(
                    sorted(set(imported.values()))
                )
            if checked["exports"]:
                detail += f", {checked['exports']} exports"
        elif checked["kind"] == KIND_TRANSLATIONS:
            tag = entry["name"].split("/", 1)[1]
            detail = f"text pool, {catalog.count} ids, {checked['bytes']} bytes of RAM"
            if tag != translations.ENGLISH:
                missing = len(catalog.missing(tag))
                detail += f", {len(catalog.keys) - missing} of {len(catalog.keys)} keys translated"
        else:
            codec = "lz" if checked["codec"] == LZ else "raw"
            detail = f"{KINDS[checked['kind']]}, preload {PRELOAD[checked['preload']]}, {checked['stored']} bytes stored ({codec}), {checked['bytes']} decoded"
        print(f"{out.name} {entry['name']}: {detail}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("out", type=Path)
    parser.add_argument("toml", type=Path, metavar="manifest.toml")
    parser.add_argument("elves", type=Path, nargs="+", metavar="elf")
    parser.add_argument("--prefix", default="arm-elf-eabi-")
    parser.add_argument("--api", required=True, help="core API major.minor")
    parser.add_argument(
        "--firmware",
        required=True,
        type=lambda v: int(v, 0),
        help="firmware build id (RV_FIRMWARE_ID)",
    )
    parser.add_argument(
        "--library",
        action="append",
        default=[],
        type=Path,
        metavar="manifest.toml",
        help="the core's core.toml or a listed library's manifest, whose "
        "exports the modules may import",
    )
    parser.add_argument(
        "--cost", type=Path, help="write what each module takes in memory to this file"
    )
    args = parser.parse_args()
    try:
        pack(
            args.prefix,
            args.out,
            args.toml,
            args.elves,
            manifest.api_word(args.api),
            args.firmware,
            args.library,
            args.cost,
        )
    except ValueError as error:
        sys.exit(f"rvx-pack: {error}")


if __name__ == "__main__":
    sys.exit(main())
