# SPDX-License-Identifier: GPL-3.0-only
"""The hook site tables as core/runtime/hooks/hooks.c keeps them in memory.
rvx_sites.h has the row counts and RVX_CALLINGS, each {argc, copy} pair of the
rows once. rvx_sites.inc has a SITE(id, address, word, kind, chain, calling) line
per row, those of site_table.inc before those of site_table_core.inc."""

import re
from pathlib import Path

ROW = re.compile(r"\{([^{}]+)\}")


def rows(path):
    """The fields of each row of a site table."""
    text = re.sub(r"/\*.*?\*/", "", path.read_text(), flags=re.S)
    table = [[field.strip() for field in row.split(",")] for row in ROW.findall(text)]
    if text.count("{") != len(table) or any(len(row) != 7 for row in table):
        raise ValueError(f"{path.name} has a row that is not seven fields in braces")
    return table


def tables(hooks):
    named = rows(hooks / "site_table.inc")
    core = rows(hooks / "site_table_core.inc")
    callings = {}
    lines = []
    for *fields, argc, copy in named + core:
        calling = (int(argc, 0), int(copy, 0))
        index = callings.setdefault(calling, len(callings))
        lines.append(f"SITE({', '.join(fields)}, {index})\n")
    header = (
        f"#define RVX_NAMED_SITES {len(named)}\n"
        f"#define RVX_CORE_SITES {len(core)}\n"
        "#define RVX_CALLINGS "
        + ", ".join(f"{{{argc}, {copy:#x}}}" for argc, copy in callings)
        + "\n"
    )
    return header, "".join(lines)


def write(source, directory):
    """Writes both files, leaving an unchanged one alone."""
    header, lines = tables(source / "runtime/hooks")
    for name, text in (("rvx_sites.h", header), ("rvx_sites.inc", lines)):
        out = Path(directory) / name
        if not out.exists() or out.read_text() != text:
            out.write_text(text)
