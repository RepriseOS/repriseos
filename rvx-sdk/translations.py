#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Named text ids for an extension's user-visible text, and the core's.

translations/en.toml beside manifest.toml names every text the descriptors
show, one snake_case key per text, in the order the ids follow. Tables group
keys; a table path and its key join with `_` to the C name, RV_TEXT(group, key):

    sleep_timer = "Sleep Timer"
    [dialog]
    question = "Clear Up Next?"      # RV_TEXT(dialog, question)

Other languages, translations/<tag>.toml, give the same keys their text.
<tag> is a language ("de") or a language and region ("zh_TW"). A key a
language lacks takes the language without region, then English. A top-level
table whose name starts with @ is the packer's, outside the C names:
["@manifest"] translates the manifest's name and description, ids 1 and 2 of
every pool.

The packed form (core/runtime/services/text.h, struct rvx_texts) is one pool per
language, English included: a count, count 16-bit offsets from the pool's
start, then the texts, each NUL-terminated. Id 0 is the empty string, 1 the
name, 2 the description, then the keys in en.toml order from 3.

    translations.py header translations/en.toml > build/translations.h
    translations.py stock core/runtime/translations/en.toml > rvx-sdk/rv_text.h
    translations.py status uk_UA --extensions <extensions checkout>/extensions
    translations.py pseudo translations/en.toml > build/xx.toml

`header` writes the RV_TEXT_<key> ids of one en.toml for -include. `stock`
writes the SDK's rv_text.h from the core's [stock] table, the words every
extension may show from the core's pool at no cost of its own. `status`
counts the keys one locale shows in its own language: the runtime's, each
extension's and Apple's strings in the Languages extension. `pseudo` writes
an accented copy of an en.toml for testing a language.
"""

import re
import struct
import sys
from pathlib import Path

import tomllib

FOLDER = "translations"
ENGLISH = "en"
TAG = re.compile(r"[a-z]{2,3}(?:_[A-Z]{2})?")
KEY = re.compile(r"[a-z][a-z0-9_]*")
# The core's en.toml table of shared words, append-only; a group like any
# other in an extension's files.
STOCK_TABLE = "stock"
# A table header and a key = "text" line with a trailing # comment, which
# states a stock word's meaning.
TABLE_LINE = re.compile(r"\s*\[\s*([a-z0-9_.\s]+?)\s*\]\s*(?:#.*)?")
MEANING_LINE = re.compile(
    r'\s*([a-z][a-z0-9_]*)\s*=\s*"(?:[^"\\]|\\.)*"\s*#\s*(.*?)\s*'
)
# The packer's tables in a language file, outside the C names.
MANIFEST_TABLE = "@manifest"
MANIFEST_TEXTS = ("name", "description")
NAME_ID, DESCRIPTION_ID, FIRST_ID = 1, 2, 3
MAX_COUNT = 0x7FFF  # ids above carry RV_TEXT_STOCK_BIT
MAX_BYTES = 64 << 10  # offsets are 16-bit
STOCK_BIT = 0x8000
MAX_DEPTH = 4  # RV_TEXT takes up to four names
COUNT_SYMBOL = "__rv_text_count"  # the module's pool size, checked by rvx-pack
# One rv_vformat conversion: an optional argument number, flags, width,
# precision, the l the core ignores, the conversion.
CONVERSION = re.compile(
    r"%(?:([1-9][0-9]*)\$)?[-0]*(\*|[0-9]*)(?:\.(\*|[0-9]*))?l?([diuxXcs%])"
)
CLASSES = {
    "d": "int",
    "i": "int",
    "u": "unsigned",
    "x": "unsigned",
    "X": "unsigned",
    "c": "char",
    "s": "text",
}


def arguments(text):
    """The arguments a template reads: argument number to its class. A
    numbered template uses no *, and numbers all its conversions."""
    conversions = [m for m in CONVERSION.finditer(text) if m[4] != "%"]
    numbered = [m for m in conversions if m[1]]
    if numbered and len(numbered) != len(conversions):
        raise ValueError("mixes numbered and plain conversions")
    found = {}
    position = 0
    for match in conversions:
        if numbered:
            if "*" in (match[2], match[3]):
                raise ValueError("a numbered template has no *")
            index = int(match[1])
            if found.setdefault(index, CLASSES[match[4]]) != CLASSES[match[4]]:
                raise ValueError(f"argument {index} has two classes")
            continue
        for star in (match[2], match[3]):
            if star == "*":
                position += 1
                found[position] = "int"
        position += 1
        found[position] = CLASSES[match[4]]
    return found


def beyond_bmp(text):
    """Whether text holds a character the iPod's fonts cannot draw: they reach
    U+FFFF, and the firmware's decoder ends a string at a longer sequence."""
    return any(ord(c) > 0xFFFF for c in text)


def flatten(table, where, path=()):
    """[(joined name, text)] of a TOML table in document order: a table's path
    and its key join with `_`, up to MAX_DEPTH levels. Every value is text
    without a NUL. A top-level table named @... is the packer's and stays
    out."""
    items = []
    for key, value in table.items():
        if not path and key.startswith("@"):
            continue
        if not KEY.fullmatch(key):
            raise ValueError(f"{where}: {key!r} is not a snake_case key")
        if len(path) == MAX_DEPTH:
            raise ValueError(
                f"{where}: {'.'.join(path + (key,))!r} is deeper than {MAX_DEPTH} levels"
            )
        if isinstance(value, dict):
            items += flatten(value, where, path + (key,))
            continue
        if not isinstance(value, str):
            raise ValueError(f"{where}: {'.'.join(path + (key,))!r} is not text")
        if "\0" in value:
            raise ValueError(f"{where}: {'.'.join(path + (key,))!r} holds a NUL")
        if beyond_bmp(value):
            raise ValueError(
                f"{where}: {'.'.join(path + (key,))!r} holds a character beyond U+FFFF"
            )
        items.append(("_".join(path + (key,)), value))
    return items


def load(path):
    """The TOML document of `path`."""
    where = f"{FOLDER}/{path.name}"
    try:
        return tomllib.loads(path.read_text(encoding="utf-8"))
    except (tomllib.TOMLDecodeError, UnicodeDecodeError) as error:
        raise ValueError(f"{where}: {error}") from None


def stock_meanings(path):
    """The meaning each [stock] word of the core's en.toml states in a # comment
    after its text, by joined name."""
    meanings, table = {}, None
    for line in path.read_text(encoding="utf-8").splitlines():
        header = TABLE_LINE.fullmatch(line)
        if header:
            table = [part.strip() for part in header[1].split(".")]
            continue
        found = MEANING_LINE.fullmatch(line)
        if found and table and table[0] == STOCK_TABLE and found[2]:
            meanings["_".join(table[1:] + [found[1]])] = found[2]
    return meanings


def read_english(path, core=False):
    """The keys of en.toml in order, with their text, [(key, text)], and how
    many of them are stock words. For the core, the [stock] table's keys come
    first, in their order."""
    where = f"{FOLDER}/{path.name}"
    table = load(path)
    for key in table:
        if key.startswith("@"):
            raise ValueError(
                f'{where}: ["{key}"] belongs in the other languages\' files'
            )
    stock = flatten(table.pop(STOCK_TABLE, {}), where) if core else []
    items = stock + flatten(table, where)
    seen = {}
    for key, value in items:
        if key in seen:
            raise ValueError(f"{where}: {key!r} names two texts")
        seen[key] = value
        if not value:
            raise ValueError(f"{where}: {key!r} is empty")
        if any(match[1] for match in CONVERSION.finditer(value)):
            raise ValueError(
                f"{where}: {key!r}: English templates number no argument; translations reorder them"
            )
    if len(items) + FIRST_ID > MAX_COUNT:
        raise ValueError(f"{where}: at most {MAX_COUNT - FIRST_ID} keys")
    return items, len(stock)


def check_tag(path):
    tag = path.stem
    where = f"{FOLDER}/{path.name}"
    if path.suffix != ".toml":
        raise ValueError(f"{where}: translations are .toml files")
    if not TAG.fullmatch(tag):
        raise ValueError(
            f"{where}: name it <language> or <language>_<REGION>, like de or zh_TW"
        )
    if tag == "zh":
        raise ValueError(f"{where}: name Chinese with its region, zh_CN or zh_TW")
    return tag


class Catalog:
    """Every language's text by id. `name` and `description` are the
    manifest's; `manifest` maps a tag to the `name` and `description` of its
    file's ["@manifest"] table. `warnings` lists stale keys and the keys each
    language lacks."""

    def __init__(self, folder, name="", description="", core=False):
        folder = Path(folder)
        self.keys, self.english, self.languages = [], {}, {}
        self.manifest = {}  # tag -> the ["@manifest"] texts
        self.warnings = []
        self.name, self.description = name, description
        if any(beyond_bmp(text) for text in (name, description) if text):
            raise ValueError(
                "manifest.toml: a name or description holds a character beyond U+FFFF"
            )
        self.stock = 0  # how many of the keys are the core's stock words
        self.meanings = {}  # stock word -> the meaning its comment states
        if not folder.is_dir():
            return
        english = folder / f"{ENGLISH}.toml"
        if not english.is_file():
            raise ValueError(f"{FOLDER}/{ENGLISH}.toml names the keys; it is missing")
        items, self.stock = read_english(english, core)
        # A stock word serves every extension in one meaning; its translators
        # and its users read that meaning beside it.
        if core:
            self.meanings = stock_meanings(english)
        for key, _ in items[: self.stock]:
            if key not in self.meanings:
                raise ValueError(
                    f"{FOLDER}/{ENGLISH}.toml: stock word {key!r} states no meaning; "
                    'write it as key = "text"  # meaning'
                )
            if "/*" in self.meanings[key] or "*/" in self.meanings[key]:
                raise ValueError(
                    f"{FOLDER}/{ENGLISH}.toml: stock word {key!r}: its meaning goes "
                    "into a C comment and holds no /* or */"
                )
        self.keys = [key for key, _ in items]
        self.english = dict(items)
        for path in sorted(folder.iterdir()):
            if path.name.startswith(".") or path == english:
                continue
            tag = check_tag(path)
            if tag == ENGLISH or tag.startswith(ENGLISH + "_"):
                raise ValueError(f"{FOLDER}/{path.name}: English is en.toml alone")
            self.languages[tag], self.manifest[tag] = self.read_language(path)
        for tag in sorted(self.languages):
            missing = self.missing(tag)
            if missing:
                self.warnings.append(
                    f"{FOLDER}/{tag}.toml lacks {len(missing)} of {len(self.keys)} keys, "
                    "shown in English: "
                    + ", ".join(missing[:5])
                    + (", ..." if len(missing) > 5 else "")
                )

    def read_language(self, path):
        """The language's texts by joined name, and its ["@manifest"] texts."""
        where = f"{FOLDER}/{path.name}"
        document = load(path)
        table = {}
        for key, value in flatten(document, where):
            if key in table:
                raise ValueError(f"{where}: {key!r} names two texts")
            table[key] = value
        manifest = document.get(MANIFEST_TABLE, {})
        if not isinstance(manifest, dict):
            raise ValueError(f'{where}: ["{MANIFEST_TABLE}"] is a table')
        for key, value in manifest.items():
            if (
                key not in MANIFEST_TEXTS
                or not isinstance(value, str)
                or not value
                or "\0" in value
                or beyond_bmp(value)
            ):
                raise ValueError(
                    f'{where}: ["{MANIFEST_TABLE}"] holds name and description, each a text'
                )
        for key in document:
            if key.startswith("@") and key != MANIFEST_TABLE:
                raise ValueError(
                    f'{where}: ["{key}"] is unknown; the @ tables are the packer\'s'
                )
        for key, value in list(table.items()):
            if key not in self.english:
                self.warnings.append(f"{where}: {key!r} is absent from en.toml; stale")
                del table[key]
                continue
            if not value:
                self.warnings.append(f"{where}: {key!r} is empty; shown in English")
                del table[key]
                continue
            try:
                english, translated = arguments(self.english[key]), arguments(value)
            except ValueError as error:
                raise ValueError(f"{where}: {key!r}: {error}") from None
            if english != translated:
                raise ValueError(
                    f"{where}: {value!r} reads other arguments than {self.english[key]!r}"
                )
        return table, manifest

    def __bool__(self):
        return bool(self.keys)

    @property
    def count(self):
        return FIRST_ID + len(self.keys)

    @property
    def tags(self):
        """Every pool's tag, English first."""
        return [ENGLISH, *sorted(self.languages)]

    def lookup(self, tag, key, fallback, tables=None):
        """The text of `key` in `tag`, else in its language, else `fallback`;
        from the language files, or from `tables` (the manifest's)."""
        tables = self.languages if tables is None else tables
        language = tag.split("_")[0]
        for table in (tables.get(tag, {}), tables.get(language, {})):
            if key in table:
                return table[key]
        return fallback

    def missing(self, tag):
        """The keys `tag` shows in English."""
        return [k for k in self.keys if self.lookup(tag, k, None) is None]

    def texts(self, tag):
        """The texts of `tag` by id."""
        return [
            "",
            self.lookup(tag, "name", self.name, self.manifest),
            self.lookup(tag, "description", self.description, self.manifest),
            *(self.lookup(tag, key, self.english[key]) for key in self.keys),
        ]

    def pool(self, tag):
        """struct rvx_texts of `tag`."""
        texts = self.texts(tag)
        offsets, at = [], 4 + 2 * len(texts)
        body = bytearray()
        for text in texts:
            offsets.append(at)
            encoded = text.encode() + b"\0"
            body += encoded
            at += len(encoded)
        if at > MAX_BYTES:
            raise ValueError(
                f"{FOLDER}/{tag}.toml: the pool needs {at} bytes, at most {MAX_BYTES}"
            )
        return struct.pack(f"<I{len(texts)}H", len(texts), *offsets) + bytes(body)

    def entries(self):
        """(name, data) of each pool entry, English first."""
        for tag in self.tags:
            yield f"{FOLDER}/{tag}", self.pool(tag)

    def header(self, symbol=True):
        """The C header of the ids: RV_TEXT_<key> and RV_TEXT_COUNT, and the
        absolute symbol rvx-pack checks the pool against when `symbol`."""
        lines = [
            "/* Generated by translations.py from translations/en.toml. */",
            "#ifndef RV_TRANSLATIONS_H",
            "#define RV_TRANSLATIONS_H",
            "#ifndef __ASSEMBLER__",
            '#include "rv_text.h"',
            "#endif",
            *(
                f"#define RV_TEXT_{key} {FIRST_ID + index}"
                for index, key in enumerate(self.keys)
            ),
            f"#define RV_TEXT_COUNT {self.count}",
        ]
        if symbol:
            lines += [
                "#ifndef __ASSEMBLER__",
                f'__asm__(".weak {COUNT_SYMBOL}\\n.set {COUNT_SYMBOL}, {self.count}\\n");',
                "#endif",
            ]
        lines.append("#endif")
        return "".join(line + "\n" for line in lines)


def stock_header(core):
    """rvx-sdk/rv_text.h from the core's Catalog: the id type, the stock bit, the
    reserved ids and one RV_TEXT_STOCK_<key> per [stock] word, numbered as the
    core's pool holds them."""
    lines = [
        "/* SPDX-License-Identifier: GPL-3.0-only */",
        "",
        "/* Text ids (docs/translations.md). Every text a descriptor shows is a",
        " * 16-bit id into the extension's pool, RV_TEXT(key) for a key of its",
        " * translations/en.toml, or one of the core's stock words below, which",
        " * cost the extension nothing. 0 is no text. Generated by the firmware",
        " * build from core/runtime/translations/en.toml. */",
        "",
        "#ifndef RV_TEXT_H",
        "#define RV_TEXT_H",
        "#include <stdint.h>",
        "",
        "typedef uint16_t rv_text_id;",
        "",
        "/* A key of translations/en.toml: RV_TEXT(key), or RV_TEXT(group, key) for a",
        " * key in a table; the path and the key join with _. Up to four levels. */",
        "#define RV_TEXT(...) RV_TEXT_PICK(__VA_ARGS__, RV_TEXT_4, RV_TEXT_3, RV_TEXT_2, RV_TEXT_1, )(__VA_ARGS__)",
        "#define RV_TEXT_PICK(a, b, c, d, macro, ...) macro",
        "#define RV_TEXT_1(a) RV_TEXT_##a",
        "#define RV_TEXT_2(a, b) RV_TEXT_##a##_##b",
        "#define RV_TEXT_3(a, b, c) RV_TEXT_##a##_##b##_##c",
        "#define RV_TEXT_4(a, b, c, d) RV_TEXT_##a##_##b##_##c##_##d",
        "/* Set on an id that reads the core's pool. */",
        f"#define RV_TEXT_STOCK_BIT {STOCK_BIT:#x}",
        "#define RV_TEXT_STOCK(...) RV_TEXT_PICK(__VA_ARGS__, RV_TEXT_STOCK_4, RV_TEXT_STOCK_3, RV_TEXT_STOCK_2, RV_TEXT_STOCK_1, )(__VA_ARGS__)",
        "#define RV_TEXT_STOCK_1(a) RV_TEXT_STOCK_##a",
        "#define RV_TEXT_STOCK_2(a, b) RV_TEXT_STOCK_##a##_##b",
        "#define RV_TEXT_STOCK_3(a, b, c) RV_TEXT_STOCK_##a##_##b##_##c",
        "#define RV_TEXT_STOCK_4(a, b, c, d) RV_TEXT_STOCK_##a##_##b##_##c##_##d",
        "/* The manifest's name and description, in every pool. */",
        f"#define RV_TEXT_MANIFEST_NAME {NAME_ID}",
        f"#define RV_TEXT_MANIFEST_DESCRIPTION {DESCRIPTION_ID}",
        "",
        "/* The stock words, translated with the core. */",
        *(
            line
            for index, key in enumerate(core.keys[: core.stock])
            for line in (
                f"/* {core.meanings[key]} */",
                f'#define RV_TEXT_STOCK_{key} (RV_TEXT_STOCK_BIT | {FIRST_ID + index}) /* "{core.english[key]}" */',
            )
        ),
        "",
        "#endif",
    ]
    return "".join(line + "\n" for line in lines)


CORE = Path(__file__).resolve().parents[1] / "core" / "runtime" / FOLDER
ACCENTS = dict(zip("aceinousyACEINOUSY", "àçéîñöüšýÀÇÉÎÑÖÜŠÝ"))


def pseudo_text(text):
    """Accented English a third longer, its conversions kept."""
    out, i = [], 0
    for match in CONVERSION.finditer(text):
        out.append("".join(ACCENTS.get(c, c) for c in text[i : match.start()]))
        out.append(match[0])
        i = match.end()
    out.append("".join(ACCENTS.get(c, c) for c in text[i:]))
    return "".join(out) + "·" * (len(text) // 3)


def pseudo(english):
    """A language file of the en.toml at `english` in pseudo text, its tables kept."""
    lines = []

    def emit(table, path):
        keys = [(k, v) for k, v in table.items() if not isinstance(v, dict)]
        if path and keys:
            lines.append("")
            lines.append(f"[{'.'.join(path)}]")
        for key, value in keys:
            lines.append(f"{key} = {quote(pseudo_text(value))}")
        for key, value in table.items():
            if isinstance(value, dict):
                emit(value, path + (key,))

    emit(load(english), ())
    return "".join(line + "\n" for line in lines)


def quote(text):
    text = text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    return '"' + text + '"'


def coverage(folder, locale, core=False):
    """(keys `locale` shows in its own language, all keys) of a translations folder."""
    catalog = Catalog(folder, core=core)
    return len(catalog.keys) - len(catalog.missing(locale)), len(catalog.keys)


def status(locale, extensions):
    """A line per package: how many of its texts `locale` shows in its own language."""
    lines = []
    if CORE.is_dir():  # the repriseos checkout; the SDK ships no runtime texts
        done, total = coverage(CORE, locale, core=True)
        lines.append(f"runtime: {done} of {total} keys")
    if extensions:
        for manifest in sorted(Path(extensions).glob("*/manifest.toml")):
            folder = manifest.parent / FOLDER
            if not folder.is_dir():
                continue
            done, total = coverage(folder, locale)
            if total:
                lines.append(f"{manifest.parent.name}: {done} of {total} keys")
        apple = Path(extensions) / "languages" / "apple"
        files = {
            p: tomllib.loads(p.read_text(encoding="utf-8"))
            for p in sorted(apple.glob("*.toml"))
        }
        found = [
            p
            for p, data in files.items()
            if data.get("language", {}).get("locale") == locale
        ]
        if found:
            strings = files[found[0]].get("strings", {})
            lines.append(
                f"languages/apple/{found[0].name}: {len(strings)} Apple strings"
            )
        else:
            lines.append(f"languages/apple: no file with locale {locale}")
    return "".join(line + "\n" for line in lines)


def main():
    import argparse

    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)
    header = commands.add_parser("header", help="print the RV_TEXT_ ids of an en.toml")
    header.add_argument("english", type=Path, metavar="translations/en.toml")
    stock = commands.add_parser(
        "stock", help="print rvx-sdk/rv_text.h from the core's en.toml"
    )
    stock.add_argument(
        "english", type=Path, metavar="core/runtime/translations/en.toml"
    )
    state = commands.add_parser("status", help="count the texts one locale translates")
    state.add_argument("locale", metavar="uk_UA")
    state.add_argument(
        "--extensions", type=Path, help="the extensions folder of a checkout"
    )
    fake = commands.add_parser("pseudo", help="print an accented copy of an en.toml")
    fake.add_argument("english", type=Path, metavar="translations/en.toml")
    args = parser.parse_args()
    try:
        if args.command == "header":
            sys.stdout.write(Catalog(args.english.parent).header())
        elif args.command == "status":
            sys.stdout.write(status(args.locale, args.extensions))
        elif args.command == "pseudo":
            sys.stdout.write(pseudo(args.english))
        else:
            sys.stdout.write(stock_header(Catalog(args.english.parent, core=True)))
    except ValueError as error:
        sys.exit(f"translations.py: {error}")


if __name__ == "__main__":
    sys.exit(main())
