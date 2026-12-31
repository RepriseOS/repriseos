# SPDX-License-Identifier: GPL-3.0-only
"""Checks the tables behind a module's RV_DESCRIPTOR for rvx-pack.

The core refuses an extension with such a mistake, or ignores the row, and
Settings > Extensions shows only that it failed. Here each one gets a message.
A table in the module's writable data can be filled in by its entry, so only
constant tables are checked.
"""

import struct
from collections import namedtuple

from manifest import site_value

SCREEN_KINDS = (
    "NONE LIST DYNAMIC_LIST CHOICE MULTI_CHOICE SLIDER TEXT CANVAS STOCK DIALOG"
    " PROGRESS STATUS"
).split()
LIST, CHOICE, MULTI_CHOICE, SLIDER, TEXT, CANVAS, DIALOG = (
    SCREEN_KINDS.index(kind)
    for kind in "LIST CHOICE MULTI_CHOICE SLIDER TEXT CANVAS DIALOG".split()
)
ROW_NONE, ROW_PUSH, ROW_ACTION, ROW_SETTING, ROW_INFO, ROW_STOCK = range(6)
# The settings every extension has: the switches of Settings > Extensions.
CORE_KEYS = {0xFFFD, 0xFFFE}
MENU_PHOTOS = 1 << 6
BACKGROUND_ROLE, BACKGROUND_BITMAP, BACKGROUND_ABOUT = 1, 2, 3
RESERVED_KEYS = {0, 0xFFFF}
# enum rv_place: its number of places, the one only RV_SCREEN_STOCK shows, and those
# whose canvas cannot wait for the disk (Home, charging and the idle clock).
PLACES, PLACE_GAMES, PLACES_OF_MAIN = 46, 45, {1, 24, 25}

# The structs of rv_api.h on the iPod, with the offsets of the fields the
# checks read. tools/tests/test_descriptor.py compares them with the header.
SIZES = {
    "rv_descriptor": 100,
    "rv_setting": 44,
    "rv_row": 28,
    "rv_context_row": 32,
    "rv_screen": 96,
    "rv_menu_entry": 68,
    "rv_control": 36,
    "rv_binding": 8,
}
OFFSETS = {
    "rv_descriptor": {
        "binding_count": 26,
        "settings": 36,
        "setting_count": 40,
        "setting_changed": 48,
        "screens": 52,
        "screen_count": 56,
        "entries": 60,
        "entry_count": 64,
        "indicator_count": 72,
        "event": 80,
        "ready": 84,
        "controls": 88,
        "control_count": 92,
        "bindings": 96,
    },
    "rv_binding": {"place": 0, "setting": 2, "screen": 4},
    "rv_control": {"screen": 4, "values": 8, "value_count": 12},
    "rv_setting": {"key": 0},
    "rv_row": {"kind": 2, "key": 4, "screen": 8, "action": 12},
    "rv_screen": {
        "id": 0,
        "kind": 6,
        "list.rows": 16,
        "list.count": 20,
        "choice.key": 16,
        "choice.labels": 20,
        "choice.count": 24,
        "text.paragraphs": 16,
        "text.count": 20,
        "canvas.draw": 16,
        "canvas.background": 24,
        "dialog.message": 16,
        "dialog.buttons": 20,
        "dialog.count": 24,
        "dialog.initial": 25,
        "dialog.message_text": 28,
        "context": 76,
        "context_count": 80,
    },
    "rv_menu_entry": {
        "menus": 0,
        "after": 4,
        "shown_by": 8,
        "row": 12,
        "host": 56,
        "host_screen": 60,
        "host_after": 64,
    },
}
HALFWORDS = {
    "key",
    "binding_count",
    "setting",
    "choice.key",
    "shown_by",
    "dialog.message",
}
BYTES = {"kind", "place", "dialog.count", "dialog.initial"}

# `pointers` holds the offsets of the words the loader fills in or moves. The
# first function of a module is at 0, and an imported one is 0 until then.
Module = namedtuple("Module", "name image data_start descriptor pointers")


# The descriptor's own record of the sizes, from offset 4, two bytes each.
RECORDED = ("rv_setting", "rv_row", "rv_screen", "rv_menu_entry", "rv_context_row")


def field(module, base, kind, name):
    at = base + OFFSETS[kind][name]
    size = "<B" if name in BYTES else "<H" if name in HALFWORDS else "<I"
    return struct.unpack_from(size, module.image, at)[0]


def has(module, base, kind, name):
    """Whether a pointer is set."""
    return (
        base + OFFSETS[kind][name] in module.pointers
        or field(module, base, kind, name) != 0
    )


def table(module, base, kind, pointer, count, element):
    """The offsets of a table's structs; none for one the module can write."""
    if not has(module, base, kind, pointer):
        return []
    start = field(module, base, kind, pointer)
    size = SIZES[element]
    total = field(module, base, kind, count)
    if not total or start + total * size > module.data_start:
        return []
    return [start + i * size for i in range(total)]


def text(module, offset):
    """The string at `offset`, None for NULL or for one made at run time."""
    if not offset or offset >= module.data_start:
        return None
    return module.image[offset : module.image.index(b"\0", offset)].decode(
        errors="replace"
    )


def tables(module):
    base = module.descriptor
    if base is None:
        return [], [], []
    return (
        table(module, base, "rv_descriptor", "settings", "setting_count", "rv_setting"),
        table(module, base, "rv_descriptor", "screens", "screen_count", "rv_screen"),
        table(module, base, "rv_descriptor", "entries", "entry_count", "rv_menu_entry"),
    )


def constant(module, pointer, count):
    """Whether the checks can see the whole table."""
    base = module.descriptor
    return base is not None and bool(
        not field(module, base, "rv_descriptor", count)
        or field(module, base, "rv_descriptor", pointer) < module.data_start
    )


class Checker:
    def __init__(self, identifier, modules, manifests):
        """`manifests` holds the manifest's table of each module."""
        self.identifier = identifier
        self.modules = modules
        self.manifests = manifests
        self.keys = None  # the declared settings, None when they are not constant
        self.screens = None  # the screen ids, None when some are not constant

    def check(self):
        for module in self.modules:
            if module.descriptor is None:
                continue
            sizes = struct.unpack_from("<I5H", module.image, module.descriptor)
            wanted = [SIZES[name] for name in ("rv_descriptor", *RECORDED)]
            if list(sizes) != wanted:
                raise ValueError(
                    f"{module.name}: built with another rv_api.h than this packer's"
                )
        main = self.modules[0]
        settings = tables(main)[0]
        keys = [field(main, s, "rv_setting", "key") for s in settings]
        for key in keys:
            if key in RESERVED_KEYS:
                raise ValueError(f"main: setting key {key} belongs to the core")
            if keys.count(key) > 1:
                raise ValueError(f"main: two settings have the key {key}")
        if constant(main, "settings", "setting_count"):
            self.keys = set(keys) | CORE_KEYS
        ids = []
        known = True
        for module, listed in zip(self.modules, self.manifests):
            named = [s for s in tables(module)[1] if has(module, s, "rv_screen", "id")]
            found = [text(module, field(module, s, "rv_screen", "id")) for s in named]
            wanted = listed.get("screens", [])
            if module.descriptor is not None or wanted or module is main:
                known &= None not in found and constant(
                    module, "screens", "screen_count"
                )
            for name in found:
                if name is not None and found.count(name) > 1:
                    raise ValueError(f"{module.name}: two screens have the id {name!r}")
            if known:
                for name in wanted:
                    if name not in found:
                        raise ValueError(
                            f"{module.name}: the manifest lists the screen {name!r},"
                            " which its descriptor lacks"
                        )
            ids += found
        if known:
            self.screens = set(ids)
        self.stock = set()
        for module, listed in zip(self.modules, self.manifests):
            self.module(module, module is main)
            if (
                listed.get("events")
                and module.descriptor is not None
                and not has(module, module.descriptor, "rv_descriptor", "event")
            ):
                raise ValueError(
                    f"{module.name}: the manifest lists events and the descriptor has"
                    " no .event callback"
                )

    def module(self, module, main):
        _, screens, entries = tables(module)
        if not main and module.descriptor is not None:
            for name, what in (
                ("setting_count", "a setting"),
                ("setting_changed", "setting_changed"),
                ("entry_count", "a menu entry"),
                ("indicator_count", "an indicator"),
                ("control_count", "a control"),
                ("binding_count", "a binding"),
                ("ready", "ready"),
            ):
                if has(module, module.descriptor, "rv_descriptor", name):
                    raise ValueError(
                        f"{module.name}: {what} belongs in the descriptor of main"
                    )
        for screen in screens:
            self.screen(module, screen, main)
        for number, entry in enumerate(entries):
            self.entry(module, entry, f"{module.name}: menu entry {number}")
        base = module.descriptor
        if main and base is not None:
            for number, control in enumerate(
                table(
                    module,
                    base,
                    "rv_descriptor",
                    "controls",
                    "control_count",
                    "rv_control",
                )
            ):
                self.control(module, control, f"{module.name}: control {number}")

            bindings = table(
                module, base, "rv_descriptor", "bindings", "binding_count", "rv_binding"
            )
            places = [field(module, b, "rv_binding", "place") for b in bindings]
            for number, (binding, place) in enumerate(zip(bindings, places)):
                where = f"{module.name}: binding {number}"
                if places.index(place) != number:
                    raise ValueError(f"{where} binds a place that has a canvas already")
                self.binding(module, binding, where, place)

    def binding(self, module, binding, where, place):
        """A place the iPod can give up, and a canvas for it."""
        if not 0 < place < PLACES or place == PLACE_GAMES:
            raise ValueError(f"{where} needs an RV_PLACE_ other than RV_PLACE_GAMES")
        key = field(module, binding, "rv_binding", "setting")
        if key:
            self.key(key, where)
        name = text(module, field(module, binding, "rv_binding", "screen"))
        if not has(module, binding, "rv_binding", "screen"):
            raise ValueError(f"{where} names no canvas")
        if name is None or self.screens is None:
            return
        if name not in self.screens:
            raise ValueError(
                f"{where} opens the screen {name!r}, which is not declared"
            )
        kinds = {
            text(m, field(m, s, "rv_screen", "id")): field(m, s, "rv_screen", "kind")
            for m in self.modules
            for s in tables(m)[1]
            if m is module or place not in PLACES_OF_MAIN
        }
        if name not in kinds:
            raise ValueError(f"{where}: this place needs a canvas of main")
        if kinds[name] != CANVAS:
            raise ValueError(f"{where} opens the screen {name!r}, which is no canvas")

    def control(self, module, control, where):
        """A page names a screen, a strip has two or three values."""
        count = field(module, control, "rv_control", "value_count")
        if has(module, control, "rv_control", "screen"):
            name = text(module, field(module, control, "rv_control", "screen"))
            if count or has(module, control, "rv_control", "values"):
                raise ValueError(f"{where} has both a screen and values")
            if name and self.screens is not None and name not in self.screens:
                raise ValueError(
                    f"{where} opens the screen {name!r}, which is not declared"
                )
            for screen in tables(module)[1]:
                if (
                    name
                    and text(module, field(module, screen, "rv_screen", "id")) == name
                    and field(module, screen, "rv_screen", "kind") != CANVAS
                ):
                    raise ValueError(
                        f"{where} opens the screen {name!r}, which is no canvas"
                    )
        elif count not in (2, 3) or not has(module, control, "rv_control", "values"):
            raise ValueError(f"{where} needs two or three values, or a screen")

    def screen(self, module, screen, main):
        def get(name):
            return field(module, screen, "rv_screen", name)

        def is_set(name):
            return has(module, screen, "rv_screen", name)

        kind = get("kind")
        where = f"{module.name}: screen {text(module, get('id'))!r}"
        if not 0 < kind < len(SCREEN_KINDS):
            raise ValueError(
                f"{where} has no kind; declare it with an RV_SCREEN_ macro"
            )
        if kind == LIST:
            if get("list.count") and not is_set("list.rows"):
                raise ValueError(f"{where} counts rows and has none")
            for n, row in enumerate(
                table(module, screen, "rv_screen", "list.rows", "list.count", "rv_row")
            ):
                self.row(module, row, f"{where}, row {n}", main and is_set("id"))
        if kind in (CHOICE, MULTI_CHOICE, SLIDER):
            if get("choice.count") and not is_set("choice.labels"):
                raise ValueError(f"{where} counts labels and has none")
            self.key(get("choice.key"), where)
        if kind == TEXT and get("text.count") and not is_set("text.paragraphs"):
            raise ValueError(f"{where} counts paragraphs and has none")
        if kind == CANVAS:
            if not is_set("canvas.draw"):
                raise ValueError(f"{where} has no draw callback")
            self.background(module, get("canvas.background"), where)
        if kind == DIALOG:
            if not is_set("dialog.buttons") or not 1 <= get("dialog.count") <= 3:
                raise ValueError(f"{where} needs 1 to 3 buttons")
            if get("dialog.initial") >= get("dialog.count"):
                raise ValueError(f"{where} opens on a button it lacks")
            if not get("dialog.message") and not is_set("dialog.message_text"):
                raise ValueError(f"{where} has no message")
        for n, row in enumerate(
            table(
                module,
                screen,
                "rv_screen",
                "context",
                "context_count",
                "rv_context_row",
            )
        ):
            self.row(module, row, f"{where}, long-press row {n}", False)

    def background(self, module, offset, where):
        if not offset or offset >= module.data_start:
            return
        kind = module.image[offset]
        bitmap = offset + 4
        if kind not in (BACKGROUND_ROLE, BACKGROUND_BITMAP, BACKGROUND_ABOUT) or (
            kind == BACKGROUND_BITMAP and bitmap not in module.pointers
        ):
            raise ValueError(
                f"{where}: the background needs a kind, and a bitmap for that kind"
            )

    def key(self, key, where):
        if self.keys is not None and key not in self.keys:
            raise ValueError(f"{where} names the setting key {key}, which main lacks")

    def row(self, module, row, where, stock):
        kind = field(module, row, "rv_row", "kind")
        target = field(module, row, "rv_row", "screen")
        if kind == ROW_PUSH:
            name = text(module, target)
            if not has(module, row, "rv_row", "screen"):
                raise ValueError(f"{where} opens no screen")
            if (
                name is not None
                and self.screens is not None
                and name not in self.screens
            ):
                raise ValueError(f"{where} opens {name!r}, which no module declares")
        elif kind == ROW_ACTION:
            if not has(module, row, "rv_row", "action"):
                raise ValueError(f"{where} has no action")
        elif kind == ROW_SETTING:
            self.key(field(module, row, "rv_row", "key"), where)
        elif kind == ROW_STOCK:
            if not stock:
                raise ValueError(
                    f"{where}: a stock row goes in a list screen of main with an id"
                )
            if target in self.stock:
                raise ValueError(f"{where}: the stock row is in two places")
            self.stock.add(target)
        elif kind != ROW_INFO:
            raise ValueError(f"{where} has no kind; declare it with an RV_ROW_ macro")

    def entry(self, module, entry, where):
        menus, shown_by, host, screen, after = (
            field(module, entry, "rv_menu_entry", name)
            for name in ("menus", "shown_by", "host", "host_screen", "host_after")
        )
        if host:
            if not screen:
                raise ValueError(f"{where} has a host and no host_screen")
            if text(module, host) == self.identifier:
                raise ValueError(f"{where} has this extension as its host")
            if menus & (menus - 1):
                raise ValueError(f"{where} with a host names at most one menu")
        elif screen or after:
            raise ValueError(f"{where} has a host_screen or host_after and no host")
        elif not menus:
            raise ValueError(f"{where} names no menu")
        elif menus & MENU_PHOTOS and field(
            module, entry, "rv_menu_entry", "after"
        ) not in (0, site_value("RES_PhotosMenu_Settings_Item", "RES_")):
            raise ValueError(f"{where} in Photos goes after RV_PHOTOS_SETTINGS or 0")
        if shown_by:
            self.key(shown_by, where)
        row = entry + OFFSETS["rv_menu_entry"]["row"]
        self.row(module, row, where, False)


def binds(module):
    """Whether the descriptor puts canvases in place of the iPod's screens."""
    base = module.descriptor
    return (
        base is not None and field(module, base, "rv_descriptor", "binding_count") > 0
    )


def check(identifier, modules, manifests):
    """Raises ValueError for a mistake in the tables of `modules`, main first.
    `manifests` holds the manifest's table of each, in the same order."""
    Checker(identifier, modules, manifests).check()
