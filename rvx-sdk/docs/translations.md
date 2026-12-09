# Translations

Every text an extension's descriptors show is a 16-bit id, `rv_text_id`, into the extension's text pool. `translations/en.toml` beside `manifest.toml` names the texts, one snake_case key per text:

```toml
sleep_timer = "Sleep Timer"
off = "Off"
minutes = "%lu Minutes"
```

Tables group keys. A table's path and the key name the text in code, joined by commas in `RV_TEXT`:

```toml
sleep_timer = "Sleep Timer"
up_next = "Up Next"

[dialog]
question = "Clear Up Next?"
detail = "The items after the current one are removed from the queue."
```

```c
RV_SCREEN_DYNAMIC_LIST("timer", RV_TEXT(sleep_timer), count, row),
RV_SCREEN_DIALOG("clear", RV_TEXT(up_next), RV_TEXT(dialog, question), RV_TEXT(dialog, detail),
                 buttons, chosen),
```

`translations/de.toml` gives the same keys their German, and the manifest's `name` and `description` under `["@manifest"]`. Bare keys come first in a file: in TOML every key after a table header belongs to that table.

```toml
sleep_timer = "Sleep-Timer"
minutes = "%lu Minuten"

["@manifest"]
name = "Sleep-Timer"
description = "Stellt den Sleep-Timer im Kontextmenü von „Sie hören“ ein."
```

The iPod shows the pool of its language. The extension needs `api = "2.12"` or newer.

## Keys and ids

| Rule | |
|---|---|
| Keys and tables are `[a-z][a-z0-9_]*` | the table path and the key join with `_` to one C name, `RV_TEXT(dialog, question)` is `RV_TEXT_dialog_question`; up to four levels; two paths that join to one name are an error |
| Ids follow the order of `en.toml` | append new keys; a reordered file rebuilds every object |
| A key and a table share a name | TOML forbids it; the key moves into the table as `label`: `RV_TEXT(accent, label)` is the setting's name, `RV_TEXT(accent, blue)` a value |
| A top-level table named `@...` is the packer's | `["@manifest"]` holds the translated `name` and `description` in a language file; `en.toml` has none, the manifest is its English |
| A changed meaning gets a new key | a translation of the old key would stay |
| Plurals are keys by convention | `minutes_one = "%lu Minute"` and `minutes = "%lu Minutes"`, chosen in code |

Id 0 is no text. Ids 1 and 2 are the manifest's name and description, `RV_TEXT_MANIFEST_NAME` and `RV_TEXT_MANIFEST_DESCRIPTION`. The keys follow from 3.

Screen ids, row ids, `host`, `host_screen`, `host_after`, asset names, extension ids and paths stay strings.

## Stock words

The core's pool holds words many extensions show. `RV_TEXT_STOCK(key)` names one, at no cost to the extension's pool, and the core translates it:

```c
static const rv_text_id labels[] = {RV_TEXT_STOCK(off), RV_TEXT_STOCK(on), RV_TEXT_STOCK(auto)};
```

`rv_text.h` lists them: `on`, `off`, `auto`, `cancel`, `later`, `reload`, `none`, `default`, `normal`, `low`, `high`, `reset`, `done`, `custom`, `mono`, `stereo`, `mode`, `state`, `strength`, `precut`, `album`, `artist`, `album_artist`, `year`, `audiobooks`, `move_up`, `move_down`, `move_to_top`, `move_to_bottom`. A word that several extensions show is a candidate; the table grows at its end.

## Text at run time

Callbacks return `const char *`: a row's `.text`, a setting's `.label_text` and `.caption_text`, a pane's `.caption_text`, `.line_text` and `.number_text`, a dynamic list's `row`, an indicator's `text`, and a screen's `.title_text`, `.caption_text`, `.dialog.message_text`, `.dialog.detail_text`, `.progress.message_text`, `.progress.detail_text` and `.text.paragraph_text`. They get the text of an id with `rv_text`:

| Call | |
|---|---|
| `rv_text(self, id)` | the text of `id` in the iPod's language; `""` for 0 |
| `rv_text_locale()` | the iPod's locale, such as `"en_US"` or `"de_DE"` |

A template goes through `rv_format`:

```c
rv_format(label, sizeof label, rv_text(self, RV_TEXT(minutes)), minutes);
```

The core builds the characters of the pools in use into the menu, title, dialog and text page fonts at boot, after each music library load and on a language switch.

A pointer `rv_text` returns stays valid until the iPod restarts, across language switches. A switch leaves it on the old language; the next call gives the new one. Rows and panes read their ids on every draw and follow at once.

## Languages

`<tag>` is a language, `de`, or a language and region, `zh_TW`. The core reads the iPod's locale, such as `de_DE`. It takes `de_DE.toml` when the extension ships one, then `de.toml`, then `en.toml`.

| Rule | Why |
|---|---|
| `en.toml` holds the keys | every other file is keyed by them |
| Chinese is `zh_CN` or `zh_TW` | the iPod offers both; each needs its own script |
| A key missing from a file shows in English | every file may cover part of the text |

Settings > Language offers the locales `en_US ja_JP cs_CZ da_DK de_DE es_ES fr_FR el_GR it_IT hu_HU nl_NL no_NO pt_PT ru_RU pl_PL fi_FI sv_SE tr_TR ko_KR zh_CN zh_TW`.

## Templates

In an extension with a translation `rv_format` reads `%2$u` as the second argument, so a translation can reorder arguments. English templates number no conversion. A template that numbers one conversion numbers all of them and uses no `*`. rvx-pack checks that each translation reads the same arguments as its English key.

## Memory

Each extension holds one pool from its start: 4 bytes, 2 per id and the texts of its language. English and German differ only in the text bytes. A switch to a language the extension holds no pool for reads that pool and keeps the old one until the iPod restarts. A switch to a language whose pool it holds reads nothing. rvx-pack prints each pool's size. Settings > Extensions names an extension from ids 1 and 2 of its pool, also when it failed to start.

## Checks

rvx-pack rejects a `translations` folder without `en.toml`, any file in it other than a `.toml`, bad key names, keys deeper than four levels, empty English text, a character beyond U+FFFF, a numbered English template, two paths joining to one name, an `@` table in `en.toml` or an unknown one elsewhere, bad tags, a translation that reads other arguments than its key, more than 32,764 keys and a pool over 64 KB. It refuses a module built against an `en.toml` with another number of keys, and a module built without the SDK's `rv.mk`. It warns about a key a language lacks, a key a language file has that `en.toml` lacks, and a module whose image holds a literal equal to an English text, such as a callback returning `"Off"`. That check skips the folder names in the manifest's `content`.

Themes name their `.rvt` files; those names are not translated.

## The runtime's texts

`payload/rvx/translations/en.toml` in the RepriseOS repository names the runtime's own texts, with the `[stock]` words first; `de.toml` translates them. The other languages' files list the stock words as bare keys, outside a table. The firmware build appends one pool per language to the asset trailer of `reprise.bin`, after the bitmaps, and writes `rv_text.h` from the `[stock]` table. The runtime reads its pool at boot, in the language the preferences file holds, and on a switch to a language it holds no pool for.

## Credits

The language switch sites were found with the notes in RepriseOS pull request 28 by zandercodes. The German of `Custom` and `Precut` comes from that pull request, as does the German of the Custom EQ and Play Next words in the extensions repository.
