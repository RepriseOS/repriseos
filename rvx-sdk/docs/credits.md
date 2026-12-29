# Credits

`credits.toml` sits beside `manifest.toml`. It names who holds the extension's own work and each outside work the extension contains. `rvx-pack` writes two pages from it: the Notice page as entry `notice` and the Licence page as entry `license`. Settings > RepriseOS Info shows both. `rvx-pack` adds the SDK code every extension links as a part: "RVX SDK", GPL-3.0-only, with a line crediting lgreitis for the files adapted from the core. A listed part of that name stops the build. A build without `credits.toml` stops.

`python3 $SDK/credits.py check credits.toml --kind extension` runs the packer's checks. `python3 $SDK/credits.py pages credits.toml --kind extension --name "My Extension"` prints both pages.

`python3 $SDK/credits.py write credits.toml --kind extension` writes the two pages as `NOTICE` and `LICENSE` beside `credits.toml`. In `NOTICE`, the last line points to the `LICENSE` file. The name and the repository come from the `manifest.toml` beside `credits.toml`. `--name` and `--repository` replace them. `--kind` takes `extension`, `theme`, `game` or `app`. `--license` fixes the package licence to one SPDX id. `--out` writes to another folder. For a game or an app, it also writes the licence texts the packer moves out of the Licence page. With `--check`, it writes nothing. It fails when a file is missing or differs.

## Where a credit goes

| What the extension uses | Where to credit it |
|---|---|
| Code, art or data from outside RepriseOS that the extension contains | a `[[part]]` |
| Code or art from RepriseOS or its contributors, also from an open pull request | a sentence in the `[package]` `notice` |
| An idea from another project, without its code or art | a sentence in the `[package]` `notice` |
| The work of a person on this extension | a name in `contributors` |

The line "Copyright (C) RepriseOS contributors" covers code from RepriseOS. An extension that reuses such code names its authors in the `notice`:

```toml
[package]
copyright = ["RepriseOS contributors"]
contributors = ["metacurb"]
notice = "Adding songs to the playback list is based on Play Next and Play Last by lgreitis and brilliant-alien."
```

## Keys

`[package]` holds the extension's own work:

| Key | |
|---|---|
| `copyright` | required: a list of copyright lines, such as `["2026 Your Name"]` |
| `contributors` | optional: a list of names, listed under "Contributors:" on the Notice page only. A repository's own tooling can keep it current |
| `license` | optional: `GPL-3.0-only`, the only licence an extension has |
| `notice`, `notice_file` | optional: free text, or the path of a file with it, on the Notice page after the contributors; one of the two |

One `[[part]]` per outside work, in the order the Notice page lists them:

| Key | |
|---|---|
| `name` | required: the part's label |
| `by` | optional: who made it |
| `source` | optional: where to find it |
| `used_for` | optional: what the extension uses it for, without "Used for" |
| `credit` | optional: one text in place of the name, `by`, `source` and `used_for` sentences |
| `license` | required: one SPDX id, an id `WITH` an SPDX exception, or `LicenseRef-<Name>` |
| `copyright` | the holders' lines. Optional for the licences that ask for no notice: GPL, LGPL, AGPL, GFDL, MPL, EPL, CDDL, EUPL, the CC-BY licences, CC0, CC-PDDC, 0BSD, MIT-0, Unlicense, WTFPL, FSFAP, BSL-1.0 and BlueOak-1.0.0. An id WITH an exception counts as its id. Optional when `license_file` has copyright lines. A line there counts when it starts with "Copyright", "(C)" or "©" in any case, after any spaces. Required for every other licence, such as MIT, BSD-2-Clause, BSD-3-Clause, Apache-2.0 and any LicenseRef |
| `license_file` | optional: the upstream licence file, relative to `credits.toml` |
| `notice` | optional: sentences after the part's paragraph. Required attribution sentences go here. Say here when you changed the work |
| `notice_file` | optional: the same from a file, such as the NOTICE file of an Apache-2.0 work; not with `notice` |

## Rules

- Write notices in paragraphs separated by blank lines; line breaks inside a paragraph join. Licence files follow the same rule. A part's notice continues the part's paragraph on the Notice page. Its further paragraphs follow as paragraphs of their own.

- A copyright value is the text after "Copyright (C)", which the packer writes. A value that starts with "Copyright", "(C)", "(c)" or "©" is printed as written, with © as (C).
- The SDK bundles the texts of the GPL and LGPL family, MPL-2.0, Apache-2.0, MIT, BSD-2-Clause, BSD-3-Clause, 0BSD, Zlib, OFL-1.1, CC-BY-3.0, CC-BY-4.0, CC-BY-SA-4.0 and CC0-1.0. A bundled text is the template. Set `license_file` when the upstream wording differs, such as a named organisation in BSD-3-Clause.
- Any other licence, a `WITH` exception and every `LicenseRef-<Name>` need `license_file`. The pages show a LicenseRef without its prefix.
- `MIT OR Apache-2.0` fails: write the licence you use. `MIT AND Zlib` fails: make one part per licence.
- The extension's section shows the GPL-3.0 text. A part shares that text when its licence is GPL-2.0-or-later or GPL-3.0-or-later. Its Notice paragraph reads "GPL-2.0-or-later, used here under GPL-3.0-only". A part under LGPL-2.1-or-later shares an LGPL-3.0-only part's text. A part under LGPL-2.0-or-later shares an LGPL-2.1 or LGPL-3.0-only part's text. A part under any other licence shows its own text.
- An LGPL-3.0 text brings the GPL-3.0 text onto the page.
- A copyright line that a part's `license_file` holds is printed once, in the file's text. The comparison ignores the marks "Copyright", "(C)" and "©", a closing "All rights reserved." and case. Parts with the same licence text share one section.
- Every text holds only the system font's characters: printable ASCII, U+00A0 to U+017F and `– — ‘ ’ “ ” „ • … € ™`. Files are UTF-8.
- The Notice page holds at most 8 KiB. A longer Notice page stops the build: shorten a notice.
- The Licence page holds at most six parts of 24,000 bytes. A longer Licence page stops the build: remove a part or split the package. A licence paragraph longer than 24,000 bytes stops the build: add blank lines to its licence file, or remove the part. An eApp's packer moves such texts to files in the eApp.

## Example

```toml
[package]
copyright = ["2026 Your Name"]
notice = """
The presets come from listening tests.
"""

[[part]]
name = "Example Filter"
by = "Upstream Author"
source = "github.com/example/filters, src/filter.c"
used_for = "the filter"
license = "GPL-2.0-or-later"
copyright = ["2006 Upstream Author"]
notice = "Modified by Your Name, 2026."

[[part]]
name = "Example Icons"
by = "Icon Author"
source = "github.com/example/icons, Icons.ttf"
used_for = "the Settings icon"
license = "MIT"
copyright = ["2016 Icon Author"]
```

The Notice page starts with the copyright lines and the licence. The manifest's `repository` gives the source line:

```text
Copyright (C) 2026 Your Name

GPL-3.0-only. Provided as is, without warranty of any kind.

Source: github.com/you/my-extension

Contributors:
Your Name
Another Name

The presets come from listening tests.

Example Filter
Copyright (C) 2006 Upstream Author

Source: github.com/example/filters, src/filter.c.
Used for the filter.
GPL-2.0-or-later, used here under GPL-3.0-only.

Modified by Your Name, 2026.

Example Icons by Icon Author. Source: github.com/example/icons, Icons.ttf. Used for the Settings icon. MIT.

The licence texts are on the Licence page.
```

The Licence page starts with the package licence. Other licence texts follow
from smallest to largest.

```text
GNU GENERAL PUBLIC LICENSE
Version 3, 29 June 2007

Copyright (C) 2007 Free Software Foundation, Inc. <https://fsf.org/> Everyone is permitted to copy and distribute verbatim copies of this license document, but changing it is not allowed.
...

–––––––––––––––––––––––––––––––––––––––––––
MIT License

Example Icons
Copyright (C) 2016 Icon Author

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

For GPL, LGPL, AGPL and GFDL, the Licence page keeps the title and text together. The Notice page lists each part's copyright lines under its name or custom credit. It omits a matching `by` name when the copyright line already names that author. Distinct authors stay in the credit.

Other sections start with the text's own title, then the names and copyright lines, then the rest of the text. A part without `copyright` that shares the package's licence text is credited on the Notice page only. A text without a title starts with the licence's short name, such as `BSD 3-Clause "New" or "Revised" License`. Parts that share an untitled file under different licences get every licence's short name, such as `BSD 2-Clause "Simplified" License and BSD 3-Clause "New" or "Revised" License`. A part on a shared bundled text adds the text's licence, so a GPL-2.0-or-later part on the GPL-3.0 text adds no name. The page starts with the first section's title.

A `license_file` has a title when its first paragraph is one line of at most 60 characters that names the licence. "The MIT License (MIT)", "MIT License", "BSD 3-Clause License" and "Apache License, Version 2.0" are titles. A first paragraph equal to the bundled text's title also counts, such as Apache's three-line title. A file that several parts share has a title when its first paragraph names the licence of any of these parts. The title heads the section and is not repeated below the names. A file that starts with its copyright lines gets the short name as its heading.

The Cupertino Icons section of the RepriseOS Licence page shows a titled file:

```text
The MIT License (MIT)

Cupertino Icons

Copyright (c) 2016 Vladimir Kharlampidi

Permission is hereby granted, free of charge, ...
```

A rule of en dashes sits between two sections in one part. A part never starts with a rule.

The page breaks into its parts between paragraphs. A section's title, names and copyright lines stay in one part. A section that runs into the next part starts that part with its short name and "(continued)", such as "GNU General Public License v3.0 (continued)". A paragraph that fills the part leaves the heading out. The short name of an untitled section with several licences names them all. A titled section uses the short name of the licence its title names. FFmpeg's LGPL v2.1 COPYING under an LGPL-2.0-or-later part and an LGPL-2.1-or-later part continues as "GNU Lesser General Public License v2.1 (continued)" in either order.
