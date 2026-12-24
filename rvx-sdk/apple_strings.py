#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Apple's stock strings in languages the iPod does not ship.

OSOS keeps its UI strings as 'Str ' resources: English in the UI bank
(ResourceRomImage), the other 20 languages in one bank each. Every language
shares the ids. The Languages extension answers those ids for a language
Apple lacks from apple/<tag>.toml, one file per language:

    [language]
    name = "Українська"     # the row in Settings > Language
    locale = "uk_UA"        # what rv_text_locale returns; picks uk.toml files
    base = "en_US"          # the Apple language stored, answering missing ids
    script = "Hebr"         # optional: an ISO 15924 script Apple's fonts lack

    [strings]
    dad0bdd = "…"           # a Str id in hex, its text

A language with a `script` shows its row while the Scripts extension draws
that script. A missing id shows the base language's text, then English. A
regional variant names its Apple language as base and holds the strings
that differ: de_CH.toml with base = "de_DE". apple/regions.toml names each of
Apple's 21 rows with its region, `de_DE = "Deutsch (Deutschland)"`; a row
shows that name while a variant of its language ships. The added rows follow
Apple's 21, sorted by name.

Apple's English stays out of the repositories. `reference` reads it from the
contributor's own osos.bin into build/. `new` starts a file with every id and
Apple's English as a comment beside it; `strip` takes those comments out
before the file is committed, and `check` refuses a comment that quotes text.

    apple_strings.py reference --inputs DIR [--compare de_DE] [-o FILE]
    apple_strings.py new --inputs DIR --name NAME --locale TAG [--base TAG] FILE
    apple_strings.py strip FILE...
    apple_strings.py check --inputs DIR FILE...   # every file of the folder
    apple_strings.py pseudo --inputs DIR --locale TAG [FILE]
    apple_strings.py pack [--inputs DIR] -o FILE FILE...

The packed form, the extension's `apple` asset (stored raw, read on demand):

    u32 magic 'RVA2', u32 count of languages, u32 bytes of this list: the
        records and the names, read in one piece
    count records: char locale[8], char base[8], u32 name, u32 offset, u32 bytes,
        char script[4]; first Apple's rows that show their region, with bytes 0,
        an empty base and an empty script, then the added languages sorted by
        name
    the names, NUL-terminated; record.name is the offset of one
    each language's bank at record.offset, record.bytes long, in the format
    of Apple's ROM resource images (ResourceRomImage), which the extension
    registers with Apple's string service as it is:
        u32 version 3, u32 index bytes, u32 type count 1
        the type record: 'Str ', u32 count, u32 flags 0, u32 entry table offset
        entries: u32 id, u32 payload offset from the index end, u32 bytes
        payloads: each text and its NUL, starting at a multiple of 4, ids
        ascending.
    The base language's date settings (its LDTm) name the month and weekday
    names by Str id, so those follow the file too.
"""

import argparse
import re
import struct
import sys
import unicodedata
from pathlib import Path

import tomllib
from translations import beyond_bmp

# The symbols header beside the script in rvx-sdk.
SYMBOLS = Path(__file__).resolve().parent / "osos-2.0.5.h"
DEFINE = re.compile(
    r"#define (ADDR_\w+|OSOS_RUNTIME_(?:BASE|FILE_OFFSET)|Resource_String) (0x[0-9a-fA-F]+)"
)
DEFINES = {k: int(v, 16) for k, v in DEFINE.findall(SYMBOLS.read_text())}
BASE = DEFINES["OSOS_RUNTIME_BASE"]
BANK_VERSION = 3
STR = "Str "
LANGUAGE_TABLE = "language"
STRINGS_TABLE = "strings"
TAG = re.compile(r"[a-z]{2,3}_[A-Z]{2}")
SCRIPT = re.compile(r"[A-Z][a-z]{3}")  # ISO 15924
# The locales Apple offers in Settings > Language; a new language takes none.
APPLE = (
    "en_US ja_JP cs_CZ da_DK de_DE es_ES fr_FR el_GR it_IT hu_HU nl_NL no_NO "
    "pt_PT ru_RU pl_PL fi_FI sv_SE tr_TR ko_KR zh_CN zh_TW"
).split()
BANKS = sorted(set(APPLE) - {"en_US"})
MAGIC = 0x32415652  # RVA2
MAX_POOL = 256 << 10
STR_TYPE = DEFINES["Resource_String"]
MAX_NAME = 47  # bytes of an endonym
MAX_LANGUAGES = 32  # LANGUAGES_MAX in the extension's languages.h
# The Str ids of the endonyms Apple's Language rows show.
ENDONYMS = range(0x0DAD0BDD, 0x0DAD0BF2)
REGIONS = "regions.toml"
PRINTF = re.compile(r"%(?:[1-9][0-9]*\$)?[-0+ #]*[0-9]*(?:\.[0-9]*)?l?([diuxXcs%@])")
STRFTIME = re.compile(r"%-?([aAbBcdeHIjmMpSTyYZ%])")


class Firmware:
    """The Str resources of the pinned OSOS image."""

    def __init__(self, inputs):
        path = Path(inputs)
        self.image = (path / "osos.bin" if path.is_dir() else path).read_bytes()
        self.load_offset = DEFINES["OSOS_RUNTIME_FILE_OFFSET"]
        self.english = self.strings(DEFINES["ADDR_ResourceRomImage"])
        self.first_bank = DEFINES.get("ADDR_LanguageBankImages")

    def offset(self, address):
        offset = address - BASE + self.load_offset
        if not self.load_offset <= offset < len(self.image):
            raise ValueError(f"{address:#x} lies outside osos.bin")
        return offset

    def language(self, locale):
        """{id: text} of an Apple language other than English. Its banks lie
        one after another from LanguageBankImages, in the order of BANKS."""
        if locale not in BANKS:
            raise ValueError(f"{locale} is none of Apple's languages with a bank")
        if self.first_bank is None:
            raise ValueError("the symbols header names no LanguageBankImages")
        address = self.first_bank
        for other in BANKS:
            if other == locale:
                return self.strings(address)
            bank = self.offset(address)
            index, types = struct.unpack_from("<II", self.image, bank + 4)
            end = 0
            for i in range(types):
                _, count, _, table = struct.unpack_from(
                    "<IIII", self.image, bank + 12 + i * 16
                )
                for j in range(count):
                    _, start, size = struct.unpack_from(
                        "<III", self.image, bank + table + j * 12
                    )
                    end = max(end, start + size)
            address += (index + end + 3) & ~3

    def strings(self, address):
        """{id: text} of the Str resources of the bank at `address`."""
        bank = self.offset(address)
        version, data, count = struct.unpack_from("<III", self.image, bank)
        if version != BANK_VERSION:
            raise ValueError(f"no resource bank at {address:#x}")
        found = {}
        for i in range(count):
            kind, entries, _, table = struct.unpack_from(
                "<IIII", self.image, bank + 12 + i * 16
            )
            if kind.to_bytes(4, "big").decode("latin-1") != STR:
                continue
            for j in range(entries):
                rid, start, size = struct.unpack_from(
                    "<III", self.image, bank + table + j * 12
                )
                raw = self.image[bank + data + start : bank + data + start + size]
                found[rid] = raw.rstrip(b"\0").decode("utf-8")
        return found


def conversions(text):
    """The printf conversions of a text, in order, or None for a strftime
    template, whose conversions a translation may reorder and choose."""
    if STRFTIME.search(text) and not re.search(r"%[ds@]", text):
        return None
    return [m[1] for m in PRINTF.finditer(text) if m[1] != "%"]


def quote(text):
    return (
        '"' + text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
    )


def comment_at(line):
    """The index of the comment in a TOML line, or -1: a # outside strings."""
    quote_char = None
    i = 0
    while i < len(line):
        c = line[i]
        if quote_char:
            if c == "\\" and quote_char == '"':
                i += 1
            elif c == quote_char:
                quote_char = None
        elif c in "\"'":
            quote_char = c
        elif c == "#":
            return i
        i += 1
    return -1


def quoting_comments(text):
    """The 1-based numbers of the lines whose comment quotes text."""
    return [
        n
        for n, line in enumerate(text.splitlines(), 1)
        if comment_at(line) >= 0 and '"' in line[comment_at(line) :]
    ]


def strip(text):
    """`text` without the comments that quote text: a whole commented line
    goes, a comment after a value is cut off."""
    out = []
    for line in text.splitlines():
        at = comment_at(line)
        if at < 0 or '"' not in line[at:]:
            out.append(line)
        elif line[:at].strip():
            out.append(line[:at].rstrip())
    return "".join(line + "\n" for line in out)


def read(path):
    """(language table, {id: text}) of an apple/<tag>.toml."""
    with open(path, "rb") as f:
        data = tomllib.load(f)
    extra = set(data) - {LANGUAGE_TABLE, STRINGS_TABLE}
    if extra:
        raise ValueError(f"{path}: unknown tables {sorted(extra)}")
    language = data.get(LANGUAGE_TABLE)
    texts = {}
    for key, value in data.get(STRINGS_TABLE, {}).items():
        if not re.fullmatch(r"[0-9a-f]{1,8}", key):
            raise ValueError(f"{path}: {key!r} is not a Str id in lowercase hex")
        if not isinstance(value, str):
            raise ValueError(f"{path}: {key} is not text")
        texts[int(key, 16)] = value
    return language, texts


def check(path, english):
    """Errors of one file against Apple's English, or of its form alone for
    None."""
    errors = []
    try:
        language, texts = read(path)
    except (ValueError, tomllib.TOMLDecodeError) as e:
        return [str(e)]
    where = Path(path).name
    for n in quoting_comments(Path(path).read_text(encoding="utf-8")):
        errors.append(
            f"{where}:{n}: a comment quotes text; apple_strings.py strip removes it"
        )
    if not isinstance(language, dict):
        errors.append(f"{where}: no [{LANGUAGE_TABLE}] table")
        language = {}
    extra = set(language) - {"name", "locale", "base", "script"}
    if extra:
        errors.append(f"{where}: unknown {LANGUAGE_TABLE} keys {sorted(extra)}")
    name, locale = language.get("name", ""), language.get("locale", "")
    base = language.get("base", "en_US")
    if not isinstance(name, str) or not name or len(name.encode()) > MAX_NAME:
        errors.append(f"{where}: name must be 1 to {MAX_NAME} bytes")
    if not isinstance(locale, str) or not TAG.fullmatch(locale):
        errors.append(f"{where}: locale must look like uk_UA")
    elif locale in APPLE:
        errors.append(f"{where}: Apple offers {locale}; {REGIONS} names its row")
    elif base not in APPLE:
        errors.append(f"{where}: base must be one of Apple's locales")
    script = language.get("script", "")
    if "script" in language and (
        not isinstance(script, str) or not SCRIPT.fullmatch(script)
    ):
        errors.append(f"{where}: script must be an ISO 15924 code like Hebr")
    if isinstance(name, str) and beyond_bmp(name):
        errors.append(f"{where}: name has a character beyond U+FFFF")
    for rid, text in texts.items():
        if beyond_bmp(text):
            errors.append(f"{where}: {rid:x} has a character beyond U+FFFF")
        if "\0" in text:
            errors.append(f"{where}: {rid:x} holds a NUL")
        if english is None:
            continue
        if rid not in english:
            errors.append(f"{where}: {rid:x} is no Str of Apple's English")
            continue
        if not text and english[rid]:
            errors.append(f"{where}: {rid:x} is empty")
        want = conversions(english[rid])
        if want is None:
            if any(
                m[1] not in "aAbBcdeHIjmMpSTyYZ%" for m in re.finditer(r"%-?(.)", text)
            ):
                errors.append(
                    f"{where}: {rid:x} uses a conversion the date template lacks"
                )
        elif conversions(text) != want:
            errors.append(
                f"{where}: {rid:x} reads {conversions(text)}, English reads {want}"
            )
    if not errors:
        try:
            pool(texts)
        except ValueError as e:
            errors.append(f"{where}: {e}")
    return errors


def read_regions(path):
    """{Apple locale: its row's name with the region} of regions.toml."""
    with open(path, "rb") as f:
        regions = tomllib.load(f)
    for locale, name in regions.items():
        if locale not in APPLE:
            raise ValueError(f"{REGIONS}: {locale!r} is no locale of Apple's list")
        if not isinstance(name, str) or not name or len(name.encode()) > MAX_NAME:
            raise ValueError(
                f"{REGIONS}: {locale} must be 1 to {MAX_NAME} bytes of text"
            )
        if beyond_bmp(name):
            raise ValueError(f"{REGIONS}: {locale} has a character beyond U+FFFF")
    return regions


def split(paths):
    """The language files and regions.toml (or None) among `paths`."""
    regions = [p for p in paths if Path(p).name == REGIONS]
    return [p for p in paths if Path(p).name != REGIONS], regions[
        0
    ] if regions else None


def shown_regions(paths, regions):
    """{Apple locale: name} of the rows a variant among `paths` relabels."""
    shown = {}
    for path in paths:
        language, _ = read(path)
        base = language.get("base", "en_US")
        if language["locale"].split("_")[0] == base.split("_")[0] and base in regions:
            shown[base] = regions[base]
    return shown


def check_all(paths, english):
    """Errors of every file of a folder, each alone and together: one file
    per locale, regions.toml naming the Apple row of every regional variant,
    and every row's name unique."""
    paths, regions_path = split(paths)
    errors = [e for path in paths for e in check(path, english)]
    regions = {}
    if regions_path:
        try:
            regions = read_regions(regions_path)
        except (ValueError, tomllib.TOMLDecodeError) as e:
            errors.append(str(e))
    if errors:
        return errors
    locales, names = {}, {}
    if english is not None:
        names = {english[i]: "Apple's list" for i in ENDONYMS if i in english}
    for path in paths:
        language, _ = read(path)
        where, locale, name = Path(path).name, language["locale"], language["name"]
        if locale in locales:
            errors.append(f"{where}: {locale} is also in {locales[locale]}")
        locales[locale] = where
        if name in names:
            errors.append(f"{where}: {name!r} is also in {names[name]}")
        names[name] = where
        base = language.get("base", "en_US")
        if locale.split("_")[0] == base.split("_")[0] and base not in regions:
            errors.append(f"{where}: {REGIONS} names no row for its base {base}")
    for locale, name in regions.items():
        if name in names and names[name] != "Apple's list":
            errors.append(f"{REGIONS}: {name!r} is also in {names[name]}")
    return errors


def collation(name):
    """A sort key that reads accented letters as their base letters."""
    decomposed = unicodedata.normalize("NFKD", name.casefold())
    return "".join(c for c in decomposed if not unicodedata.combining(c)), name


def pool(texts):
    """The bank image of {id: text}: Apple's ROM resource format."""
    ids = sorted(texts)
    index = 12 + 16 + 12 * len(ids)
    payload = bytearray()
    entries = []
    for rid in ids:
        payload += b"\0" * (-len(payload) % 4)
        text = texts[rid].encode() + b"\0"
        entries.append(struct.pack("<III", rid, len(payload), len(text)))
        payload += text
    head = struct.pack("<III", BANK_VERSION, index, 1)
    head += struct.pack("<IIII", STR_TYPE, len(ids), 0, 12 + 16)
    image = head + b"".join(entries) + bytes(payload)
    if len(image) > MAX_POOL:
        raise ValueError(f"a bank of {len(image):,} bytes exceeds {MAX_POOL:,}")
    return image


def pack(paths):
    """The `apple` asset of the files at `paths`."""
    paths, regions_path = split(paths)
    regions = shown_regions(paths, read_regions(regions_path) if regions_path else {})
    languages = []
    for path in paths:
        language, texts = read(path)
        languages.append((language, pool(texts)))
    languages.sort(key=lambda item: collation(item[0]["name"]))
    languages[:0] = [
        ({"locale": k, "name": v}, b"") for k, v in sorted(regions.items())
    ]
    if len(languages) > MAX_LANGUAGES:
        raise ValueError(
            f"{len(languages)} rows; the extension reads at most {MAX_LANGUAGES}"
        )
    head = 12 + len(languages) * 32
    names = bytearray()
    name_at = []
    for language, _ in languages:
        name_at.append(head + len(names))
        names += language["name"].encode() + b"\0"
    names += b"\0" * (-len(names) % 4)
    offset = head + len(names)
    records = bytearray(struct.pack("<III", MAGIC, len(languages), offset))
    pools = bytearray()
    for (language, data), name in zip(languages, name_at):
        records += struct.pack(
            "<8s8sIII4s",
            language["locale"].encode(),
            language.get("base", "en_US").encode() if data else b"",
            name,
            offset + len(pools),
            len(data),
            language.get("script", "").encode(),
        )
        pools += data + b"\0" * (-len(data) % 4)
    return bytes(records + names + pools)


def write_reference(firmware, out, compare=None):
    """Every English Str as a commented line: id, English, the comparison."""
    lines = [
        "# Apple's English Str resources, read from osos.bin. Keep out of Git.",
        "",
    ]
    for rid, text in sorted(firmware.english.items()):
        lines.append(f"# {quote(text)}")
        if compare and rid in compare:
            lines.append(f"#   {quote(compare[rid])}")
        lines.append(f"# {rid:x} = ")
        lines.append("")
    out.write_text("\n".join(lines), encoding="utf-8")


def write_new(firmware, out, name, locale, base):
    """A new language file: the language table, then every id commented out
    with Apple's English in a comment beside it, for `strip` to remove."""
    lines = [
        f"[{LANGUAGE_TABLE}]",
        f"name = {quote(name)}",
        f'locale = "{locale}"',
        f'base = "{base}"',
        "",
        f"[{STRINGS_TABLE}]",
    ]
    lines += [
        f'# {rid:x} = ""  # {quote(text)}'
        for rid, text in sorted(firmware.english.items())
    ]
    out.write_text("\n".join(lines + [""]), encoding="utf-8")


ACCENTS = dict(zip("aceinousyACEINOUSY", "àçéîñöüšýÀÇÉÎÑÖÜŠÝ"))


def pseudo_text(text):
    """Accented English a third longer, conversions kept."""
    parts = re.split(r"(%-?[0-9.$l]*[a-zA-Z@%])", text)
    out = "".join(
        p if i % 2 else "".join(ACCENTS.get(c, c) for c in p)
        for i, p in enumerate(parts)
    )
    return out + "·" * (len(text) // 3)


def write_pseudo(firmware, out, locale):
    lines = [
        f"[{LANGUAGE_TABLE}]",
        f'name = "Pseudo {locale}"',
        f'locale = "{locale}"',
        "",
    ]
    lines.append(f"[{STRINGS_TABLE}]")
    lines += [
        f"{rid:x} = {quote(pseudo_text(t))}"
        for rid, t in sorted(firmware.english.items())
    ]
    out.write_text("\n".join(lines + [""]), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    for command in ("reference", "new", "check", "pseudo", "pack"):
        p = sub.add_parser(command)
        p.add_argument(
            "--inputs", required=command != "pack", help="osos.bin or its folder"
        )
    sub.add_parser("strip").add_argument("files", type=Path, nargs="+")
    sub.choices["reference"].add_argument(
        "-o", "--out", type=Path, default=Path("build/apple-strings.toml")
    )
    sub.choices["reference"].add_argument(
        "--compare", metavar="TAG", help="an Apple language shown with the English"
    )
    sub.choices["new"].add_argument("--name", required=True)
    sub.choices["new"].add_argument("--locale", required=True)
    sub.choices["new"].add_argument("--base", default="en_US")
    sub.choices["new"].add_argument("file", type=Path)
    sub.choices["check"].add_argument("files", type=Path, nargs="+")
    sub.choices["pseudo"].add_argument("--locale", default="xx_XX")
    sub.choices["pseudo"].add_argument(
        "file", type=Path, nargs="?", help="default build/<locale>.toml"
    )
    sub.choices["pack"].add_argument("-o", "--out", type=Path, required=True)
    sub.choices["pack"].add_argument("files", type=Path, nargs="*")
    args = parser.parse_args()

    if args.command == "strip":
        for path in args.files:
            path.write_text(strip(path.read_text(encoding="utf-8")), encoding="utf-8")
        return
    firmware = Firmware(args.inputs) if args.inputs else None
    if args.command == "reference":
        args.out.parent.mkdir(parents=True, exist_ok=True)
        write_reference(
            firmware,
            args.out,
            firmware.language(args.compare) if args.compare else None,
        )
        print(f"{len(firmware.english)} strings: {args.out}")
    elif args.command == "new":
        if args.file.exists():
            sys.exit(f"{args.file} exists")
        write_new(firmware, args.file, args.name, args.locale, args.base)
    elif args.command == "pseudo":
        out = args.file or Path("build") / f"{args.locale}.toml"
        out.parent.mkdir(parents=True, exist_ok=True)
        write_pseudo(firmware, out, args.locale)
    elif args.command == "check":
        errors = check_all(args.files, firmware.english)
        if errors:
            sys.exit("\n".join(errors))
        for path in split(args.files)[0]:
            _, texts = read(path)
            size = len(pool(texts))
            share = 100 * len(texts) // len(firmware.english)
            print(
                f"{path.name}: {len(texts)} of {len(firmware.english)} strings ({share}%), {size:,} bytes"
            )
    elif args.command == "pack":
        # Without osos.bin, as in CI, the files' form alone.
        errors = check_all(args.files, firmware.english if firmware else None)
        if errors:
            sys.exit("\n".join(errors))
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_bytes(pack(args.files))


if __name__ == "__main__":
    main()
