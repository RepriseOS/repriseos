#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The lists a manifest holds beside its header, and the message for one that is
too large. manifest_lists.h describes the bytes, manifest_lists.c reads them.

    capabilities = ["player", "background"]
                                 # what the extension uses, from CAPABILITIES;
                                 # shown on its page
    memory = "256k"              # the heap it expects to stay under: k or m
    open_at_start = "home"       # the screen an interface opens at startup
    reads = ["data:playback-log", "content:Themes"]
                                 # data and content folders of other extensions
    writes = ["/iPod_Control/iTunes"]
                                 # folders on the disk it writes to
    site_request = "https://github.com/RepriseOS/reversing/issues/1"
                                 # the request for named sites in place of the raw ones

    [[module]]
    events = ["song", "minute"]  # what the module's event callback gets, from EVENTS;
                                 # track-ended in one module at most

    [[site]]
    argc = 4
    stack = 1                    # Apple's stack arguments, at most 3, after argc 4
    expected = 0x1b0119f6        # kind call takes a BL with a condition

encode() gives the flags and the bytes that go in front of the texts. Every
text offset in the header and records counts from the start of these bytes.
item_sizes() and check_size() name the largest items of a manifest over the limit.
"""

import re
import struct
from typing import NamedTuple

# Bit numbers of the u32 list. Never reused or reordered.
CAPABILITIES = {
    "interface": 0,
    "player": 1,
    "stock-settings": 2,
    "alarms": 3,
    "usb": 4,
    "accessory": 5,
    "pcm": 6,
    "colors": 7,
    "manage-extensions": 8,
    "raw-sites": 9,
    "files-write": 10,
    "background": 11,
    "smooth-motion": 12,
}
# The values of enum rv_event.
EVENTS = {
    "track-ended": 1,
    "song": 2,
    "chapter": 3,
    "artwork": 4,
    "position": 5,
    "play-state": 6,
    "play-order": 7,
    "queue": 8,
    "volume": 9,
    "hold": 10,
    "disk-mode": 11,
    "library": 12,
    "backlight": 13,
    "wake": 14,
    "clock-set": 15,
    "minute": 16,
    "power": 17,
    "alarm": 18,
    "battery": 19,
}
# Bits of the header's flags, in the order of the lists.
FLAGS = {
    "capabilities": 1 << 3,
    "events": 1 << 4,
    "memory": 1 << 5,
    "raw sites": 1 << 6,
    "open_at_start": 1 << 7,
    "reads": 1 << 8,
    "writes": 1 << 9,
    "site_request": 1 << 10,
}
RAW_CONDITIONAL = 1 << 2
MAX_STACK = 3
MAX_TEXTS = 8  # RVX_LIST_TEXTS_MAX
# The keys these lists add to manifest.py's MANIFEST_KEYS, MODULE_KEYS and
# SITE_KEYS.
MANIFEST_KEYS = {
    "capabilities",
    "memory",
    "open_at_start",
    "reads",
    "writes",
    "site_request",
}
MODULE_KEYS = {"events"}
SITE_KEYS = {"stack"}

ID_PATTERN = re.compile(r"[a-z][a-z0-9_-]{0,31}")
CONTENT_PATTERN = re.compile(r"[A-Z][a-z0-9]{1,15}")
# The core's folders; the pattern fixes the case, so an exact match covers FAT's.
CONTENT_RESERVED = {"Extensions", "Data", "Settings", "Firmware", "Crashes", "Logs"}
TEXT_FIELDS = (
    "id",
    "name",
    "description",
    "version",
    "author",
    "license",
    "repository",
)
HEADER_BYTES = 56
SITE_BYTES = 12
MODULE_BYTES = 8
MAX_BYTES = 1024  # MAX_MANIFEST in core/runtime/loader/package.h

MEMORY_PATTERN = re.compile(r"([1-9][0-9]{0,5})([km])")
REQUEST_PATTERN = re.compile(
    r"https://github\.com/[A-Za-z0-9-]+/[A-Za-z0-9._-]+/issues/[1-9][0-9]*"
)
# What a FAT name cannot hold, and the short form of a long name.
PATH_UNSAFE = re.compile(r'[\\:*?"<>|]|~[0-9]')


# The capability of each core export that starts with the text. `reprise_` names
# are those of the library reprise.
USES = {
    "rv_ui_renderer_set": "interface",
    "rv_stock_screen_replace": "interface",
    "rv_player_": "player",
    "rv_queue_": "player",
    "rv_stock_setting_": "stock-settings",
    "rv_stock_menu_item_": "stock-settings",
    "rv_stock_date_time_set": "stock-settings",
    "rv_alarm_": "alarms",
    "rv_sleep_timer_": "alarms",
    "rv_usb_": "usb",
    "rv_accessory_": "accessory",
    "rv_pcm_": "pcm",
    "rv_ui_look_set": "colors",
    "reprise_extension_logging_set": "manage-extensions",
    "reprise_extension_smooth_motion_set": "manage-extensions",
    "reprise_extension_startup_set": "manage-extensions",
    "reprise_restart": "manage-extensions",
}
# What only the author can tell.
DECLARED = {"background", "smooth-motion"}


class Lists(NamedTuple):
    flags: int
    data: bytes
    sizes: list  # (name, bytes) for each list present


def names(value, label, known=None):
    """A list of distinct strings, checked; each in `known` when given."""
    if not isinstance(value, list) or not all(isinstance(v, str) for v in value):
        raise ValueError(f"{label} is a list of strings")
    if len(set(value)) != len(value):
        raise ValueError(f"{label} repeats an entry")
    for name in value:
        if known is not None and name not in known:
            raise ValueError(f"{label}: {name!r} is not one of {', '.join(known)}")
    return value


def mask(value, label, known):
    return sum(1 << known[name] for name in names(value, label, known))


def text(value, label):
    if not isinstance(value, str) or not value or "\0" in value:
        raise ValueError(f"{label} is a text")
    return value.encode() + b"\0"


def counted(values, label):
    if len(values) > MAX_TEXTS:
        raise ValueError(f"{label} lists at most {MAX_TEXTS} entries")
    if not values:
        return b""
    return bytes([len(values)]) + b"".join(text(v, label) for v in values)


def memory(document):
    """The memory key in KiB, 0 without one."""
    if "memory" not in document:
        return 0
    value = document["memory"]
    match = MEMORY_PATTERN.fullmatch(value) if isinstance(value, str) else None
    size = int(match[1]) * (1024 if match[2] == "m" else 1) if match else 0
    if not 0 < size <= 0xFFFF:
        raise ValueError(f'memory is a size such as "256k" or "1m", not {value!r}')
    return size


def reads(document):
    """The folders of other extensions the extension reads, checked."""
    own = document.get("content", [])
    own = [own] if isinstance(own, str) else own
    for name in names(document.get("reads", []), "reads"):
        place, _, folder = name.partition(":")
        if place == "data" and ID_PATTERN.fullmatch(folder):
            if folder == document.get("id"):
                raise ValueError(f"reads: {name} is the extension's own folder")
        elif place == "content" and CONTENT_PATTERN.fullmatch(folder):
            if folder in own:
                raise ValueError(f"reads: {name} is the extension's own folder")
            if folder in CONTENT_RESERVED:
                raise ValueError(f"reads: {name} belongs to the core")
        else:
            raise ValueError(
                f"reads: {name!r} is not data: and an extension id,"
                " or content: and a content folder"
            )
    return document.get("reads", [])


def writes(document):
    """The disk folders the extension writes to, checked. FAT compares names
    without case and drops dots and spaces at their end."""
    value = names(document.get("writes", []), "writes")
    if len({path.lower() for path in value}) != len(value):
        raise ValueError("writes repeats an entry")
    for path in value:
        parts = path.split("/")
        if path[:1] != "/" or not path.isprintable() or PATH_UNSAFE.search(path):
            raise ValueError(f"writes: {path!r} is not a path from the disk's root")
        for part in parts[1:]:
            if not part or part[-1] in ". " or part[0] == " ":
                raise ValueError(f"writes: {path!r} has the bad folder name {part!r}")
        if parts[1].lower() == "reprise":
            raise ValueError(f"writes: {path} belongs to the core")
    return value


def is_conditional(site):
    """Whether the call the site expects is a BL with a condition."""
    expected = site.get("expected")
    return (
        site.get("kind") == "call"
        and isinstance(expected, int)
        and expected >> 24 & 0xF == 0xB
        and expected >> 28 < 0xE
    )


def raw_bits(site):
    """The raw sites list's byte for one [[site]]."""
    label = f"site {site.get('name')}"
    stack = site.get("stack", 0)
    if type(stack) is not int or not 0 <= stack <= MAX_STACK:
        raise ValueError(f"{label}: stack is 0 to {MAX_STACK}")
    if stack and (site.get("kind") == "word" or site.get("argc", 0) != 4):
        raise ValueError(f"{label}: stack arguments follow argc = 4")
    return stack | (RAW_CONDITIONAL if is_conditional(site) else 0)


def used(document, imports):
    """The capabilities a package uses, from the names its modules import and its
    manifest."""
    found = {
        capability
        for name in imports
        for prefix, capability in USES.items()
        if (name.startswith(prefix) if prefix[-1] == "_" else name == prefix)
    }
    if document.get("site"):
        found.add("raw-sites")
    if document.get("writes"):
        found.add("files-write")
    return found


def check_capabilities(document, imports):
    """Raises when the manifest's capabilities differ from what the package uses."""
    listed = set(document.get("capabilities", [])) - DECLARED
    found = used(document, imports)
    if listed == found:
        return
    right = [name for name in CAPABILITIES if name in found]
    right += [n for n in document.get("capabilities", []) if n in DECLARED]
    quoted = ", ".join(f'"{name}"' for name in right)
    raise ValueError(
        f"capabilities differs from what the extension uses: set capabilities = [{quoted}]"
        if right
        else "the extension uses none of its capabilities: remove the key"
    )


def encode(document):
    """The Lists of a parsed manifest.toml. The rest of the document is checked
    by manifest.py."""
    modules, sites = document.get("module", []), document.get("site", [])
    capabilities = mask(document.get("capabilities", []), "capabilities", CAPABILITIES)
    events = [
        mask(module.get("events", []), f"module {module.get('name')}: events", EVENTS)
        for module in modules
    ]
    if sum("track-ended" in module.get("events", []) for module in modules) > 1:
        raise ValueError("one module takes the event track-ended")
    raw = bytes(raw_bits(site) for site in sites)
    written = writes(document)
    for present, name, reason in (
        (sites, "raw-sites", "a [[site]]"),
        (written, "files-write", "writes"),
        ("open_at_start" in document, "interface", "open_at_start"),
        ("site_request" in document, "raw-sites", "site_request"),
    ):
        if present and not capabilities >> CAPABILITIES[name] & 1:
            raise ValueError(f"{reason} needs the capability {name}")
    if "open_at_start" in document and document.get("library"):
        raise ValueError("a library has no open_at_start")
    request = document.get("site_request")
    if request is not None and (
        not isinstance(request, str) or not REQUEST_PATTERN.fullmatch(request)
    ):
        raise ValueError("site_request is the https://github.com/ URL of an issue")
    size = memory(document)
    lists = {
        "capabilities": struct.pack("<I", capabilities) if capabilities else b"",
        "events": struct.pack(f"<{len(events)}I", *events) if any(events) else b"",
        "memory": struct.pack("<H", size) if size else b"",
        "raw sites": raw if any(raw) else b"",
        "open_at_start": text(document["open_at_start"], "open_at_start")
        if "open_at_start" in document
        else b"",
        "reads": counted(reads(document), "reads"),
        "writes": counted(written, "writes"),
        "site_request": text(request, "site_request") if request else b"",
    }
    return Lists(
        sum(FLAGS[name] for name, data in lists.items() if data),
        b"".join(lists[name] for name in FLAGS),
        [(name, len(lists[name])) for name in FLAGS if lists[name]],
    )


def item_sizes(document, lists):
    """(name, bytes) for everything in the compiled manifest of a checked
    document. The sum is its size."""

    def length(*texts):
        return sum(len(t.encode()) + 1 for t in texts)

    content = document.get("content", [])
    content = [content] if isinstance(content, str) else content
    libraries = document.get("libraries", {})
    libraries = libraries.get("required", []) + libraries.get("optional", [])
    items = [("header", HEADER_BYTES)]
    items += [(field, length(document[field])) for field in TEXT_FIELDS]
    items += [("note", length(document.get("note", "")))]
    items += [("content", length(*content)), ("libraries", length(*libraries))]
    items += [
        (
            f"module {module['name']}",
            MODULE_BYTES + length(module["name"], *module.get("screens", [])),
        )
        for module in document["module"]
    ]
    items += [
        (f"site {site['name']}", SITE_BYTES + length(site["name"]))
        for site in document.get("site", [])
    ]
    return [item for item in items if item[1]] + lists.sizes


def check_size(document, lists, limit=MAX_BYTES):
    """The compiled size. Raises when it is over `limit`, with the largest items
    the author can shorten."""
    items = item_sizes(document, lists)
    total = sum(size for _, size in items)
    if total <= limit:
        return total
    largest = sorted(items[1:], key=lambda item: -item[1])[:5]
    raise ValueError(
        f"the compiled manifest is {total} bytes, the core reads {limit}."
        f" Shorten it by {total - limit}. The largest items: "
        + ", ".join(f"{name} {size}" for name, size in largest)
    )
