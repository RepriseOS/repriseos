#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Write NOTICE and LICENSE beside the credits.toml of the core.

tools/write_credits.py          write the files
tools/write_credits.py --check  fail when a file differs
"""

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "rvx-sdk"))
import credits  # noqa: E402

REPOSITORY = "https://github.com/RepriseOS/repriseos"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    try:
        stale = credits.write_files(
            ROOT / "payload/rvx/credits.toml",
            kind=None,
            name="RepriseOS",
            repository=REPOSITORY,
            license="GPL-3.0-only",
            check_only=args.check,
        )
    except credits.CreditsError as error:
        sys.exit(f"credits: {error}")
    for file in stale:
        print(("out of date: " if args.check else "wrote ") + file)
    return 1 if stale and args.check else 0


if __name__ == "__main__":
    sys.exit(main())
