# SPDX-License-Identifier: GPL-3.0-only
"""The RVX runtime's texts, core/runtime/translations/<tag>.toml, with the
[stock] words first (rvx-sdk/translations.py): translations.h with the
runtime's RV_TEXT_<key> ids, rvx-sdk/rv_text.h with the stock ids every
extension builds against, and one pool per language for the asset trailer."""

import sys
from pathlib import Path

import tomllib

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "rvx-sdk"))
import translations

SDK = Path(__file__).resolve().parents[2] / "rvx-sdk"
NAME = "RepriseOS"  # id 1 of the runtime's pools


def catalog(source):
    """The runtime's texts under `source`, the core folder."""
    folder = source / "runtime"
    texts = translations.Catalog(folder / translations.FOLDER, NAME, "", core=True)
    roster = tomllib.loads(
        (source.parent / "contributors.toml").read_text(encoding="utf-8")
    )
    firmware = contributor_lines(roster, "firmware")
    installer = contributor_lines(roster, "installer")
    texts.keys.extend(("info_firmware_contributors", "info_installer_contributors"))
    for table in (texts.english, *texts.languages.values()):
        table["info_firmware_contributors"] = firmware
        table["info_installer_contributors"] = installer
    return texts


def contributor_lines(roster, group):
    maintainers = {name.casefold() for name in roster["maintainers"][group]}
    return "\n".join(
        f"{name} (Maintainer)" if name.casefold() in maintainers else name
        for name in roster[group]
    )


def write(directory, texts, sdk=SDK):
    """Writes translations.h into `directory` and rv_text.h into the SDK when
    either changed: the SDK ships the stock ids, so a change there is an SDK
    change."""
    for out, text in (
        (Path(directory) / "translations.h", texts.header(symbol=False)),
        (Path(sdk) / "rv_text.h", translations.stock_header(texts)),
    ):
        if not out.exists() or out.read_text() != text:
            out.write_text(text)
