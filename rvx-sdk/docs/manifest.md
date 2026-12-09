# Manifest

`manifest.toml` names the extension, its modules and its assets. The docstring of `manifest.py` in the SDK gives the full format with every rule.

| Key | |
|---|---|
| `id` | `[a-z][a-z0-9_-]{0,31}`, the file name before `.rvx` and the settings owner |
| `name`, `description` | what Settings > Extensions shows; the description is one plain sentence. A [language file](translations.md) translates both under `["@manifest"]` |
| `version`, `author`, `license` | shown on the extension's page; the licence is GPL-3.0 compatible |
| `repository` | an `https://` URL of at most 167 characters where listeners report problems; the crash screen shows it when the extension crashes |
| `api` | the oldest core API major.minor the extension runs on, see [Versions](modules.md#versions) |
| `category` | where Settings > Extensions lists it: `effects`, `media`, `codecs` (API 2.6), `system` or `other` |
| `library` | optional: `true` for a library, which other extensions call and Settings > Extensions lists under Libraries; see [Libraries](modules.md#libraries) |
| `stability` | optional: `alpha`, `beta` or `stable`, the author's word |
| `note` | optional: one line under the version, such as "Ported from Rockbox" |
| `content` | optional: a folder under `/Reprise/` the extension reads, or a list of them; one owner per folder |
| `[libraries]` | optional: two lists, `required` and `optional`, of the library ids whose functions the modules call; at most four ids in all; see [Libraries](modules.md#libraries) |
| `exports` | a library's functions, by C name |
| `[[module]]` | one table per module: `name`; `trigger`, which is `always` for the first module, `main`, and `screen` or `manual` for the others; `screens` with `trigger = "screen"`; `preload` for a module after `main`; see [Triggers](modules.md#triggers) |
| `[[asset]]` | `name`, `file`, and optionally `kind`, `preload` and `compress`, see [Assets](assets.md) |
| `[[site]]` | a raw hook site, see [Raw sites](raw-sites.md) |

Extension Info lists a category it has no row for under Other.

```toml
id = "balance"
name = "Balance"
description = "Shift the sound towards the left or right ear in decibel steps, or play one ear only."
version = "0.1.0"
author = "RepriseOS contributors"
license = "GPL-3.0-only"
repository = "https://github.com/RepriseOS/extensions"
api = "2.12"
category = "effects"

[[module]]
name = "main"
trigger = "always"

[[module]]
name = "editor"
trigger = "screen"
screens = ["editor"]

[[asset]]
name = "settings-balance"
file = "assets/settings-balance.png"
kind = "icon"
```
