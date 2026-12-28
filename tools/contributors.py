#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Refresh the RepriseOS contributor lists from the public default branches.

GitHub resolves each commit's author and co-authors to their accounts. The
roster contributors.toml gets one list per repository: the author of the first
commit, then the others by commits. The root credits.toml gets the firmware
list. The contributors workflow runs this after every push to the default branch, with
a token that can read the repositories' collaborators.

    GH_TOKEN=... tools/contributors.py --summary summary.md
"""

import argparse
import json
import re
import subprocess
from pathlib import Path
from urllib.parse import quote

import tomllib

ROOT = Path(__file__).resolve().parents[1]
ROSTER = ROOT / "contributors.toml"
CONFIG = ROOT / "tools/contributors.toml"
REPOSITORIES = {
    "firmware": "RepriseOS/repriseos",
    "installer": "RepriseOS/installer",
    "extensions": "RepriseOS/extensions",
    "homebrew": "RepriseOS/homebrew",
}
HISTORY = """
query($owner: String!, $name: String!, $oid: GitObjectID!, $path: String, $endCursor: String) {
  repository(owner: $owner, name: $name) {
    object(oid: $oid) {
      ... on Commit {
        history(first: 100, after: $endCursor, path: $path) {
          pageInfo { hasNextPage endCursor }
          nodes {
            oid
            parents { totalCount }
            authors(first: 20) { nodes { name email user { login } } }
          }
        }
      }
    }
  }
}
"""
BOT_EMAIL = re.compile(r"\[bot\]@users\.noreply\.github\.com$", re.I)
LINE = re.compile(r"^contributors = \[.*\]\n", re.M)


def api(*arguments):
    output = subprocess.check_output(["gh", "api", *arguments], text=True)
    return json.loads(output)


def repository_tip(repository):
    """The commit at the tip of the public repository's default branch."""
    metadata = api(f"repos/{repository}")
    if metadata["private"]:
        raise ValueError(f"{repository}: contributor sources must be public")
    branch = quote(metadata["default_branch"], safe="/")
    return api(f"repos/{repository}/git/ref/heads/{branch}")["object"]["sha"]


def commit_history(repository, revision, path=None):
    """The commits reachable from `revision`, each with its authors; with
    `path`, only those that changed it."""
    owner, name = repository.split("/")
    arguments = [
        "graphql",
        "--paginate",
        "--slurp",
        "-f",
        f"query={HISTORY}",
        "-f",
        f"owner={owner}",
        "-f",
        f"name={name}",
        "-f",
        f"oid={revision}",
    ]
    if path:
        arguments += ["-f", f"path={path}"]
    commits = []
    for page in api(*arguments):
        target = ((page.get("data") or {}).get("repository") or {}).get("object")
        if not target:
            raise ValueError(f"{repository}: unable to read {revision}")
        commits += target["history"]["nodes"]
    if not path and (not commits or commits[0]["oid"] != revision):
        raise ValueError(f"{repository}: unable to read the pinned branch tip")
    return commits


def repository_maintainers(repository, logins):
    """Check effective access, including team and organisation grants."""
    maintainers = set()
    for login in sorted({name.casefold() for name in logins}):
        record = api(f"repos/{repository}/collaborators/{login}/permission")
        permission = record.get("permission") if isinstance(record, dict) else None
        # GitHub maps maintain to write and triage to read in this field.
        if permission in ("admin", "write"):
            maintainers.add(login)
        elif permission not in ("read", "none"):
            raise ValueError(f"{repository}: incomplete permission for {login}")
    return maintainers


def first_author(commits, exclude, exclude_emails):
    """The account that authored the oldest commit, or None. Histories list the
    newest commit first, and a commit lists its author before its co-authors."""
    for commit in reversed(commits):
        if commit["parents"]["totalCount"] > 1:
            continue
        author = next(iter(commit["authors"]["nodes"]), None)
        login = ((author or {}).get("user") or {}).get("login")
        if (
            not login
            or login.casefold().endswith("[bot]")
            or login.casefold() in {name.casefold() for name in exclude}
            or author["email"].casefold() in {e.casefold() for e in exclude_emails}
        ):
            return None
        return login
    return None


def ranked(commits, manual, exclude, exclude_emails, unresolved):
    """The accounts behind `commits` and the `manual` names: the author of
    the first commit, then the others by commits. A commit counts once per
    person; merges do not count. Authors without an account go into
    `unresolved` as (name, email, commit)."""
    exclusions = {name.casefold() for name in exclude}
    emails = {email.casefold() for email in exclude_emails}
    # The manual names count one commit each, so they sort behind everyone
    # with commits of their own.
    names = {name.casefold(): name for name in manual}
    tally = dict.fromkeys(names, 1)
    for commit in commits:
        if commit["parents"]["totalCount"] > 1:
            continue
        people = set()
        for author in commit["authors"]["nodes"]:
            login = (author["user"] or {}).get("login")
            if author["email"].casefold() in emails:
                continue
            if login:
                if (
                    not login.casefold().endswith("[bot]")
                    and login.casefold() not in exclusions
                ):
                    people.add(login)
            elif not (
                BOT_EMAIL.search(author["email"])
                or author["name"].casefold().removesuffix("[bot]") in exclusions
            ):
                unresolved.append((author["name"], author["email"], commit["oid"]))
        for login in people:
            key = login.casefold()
            names[key] = login
            tally[key] = tally.get(key, 0) + 1
    creator = first_author(commits, exclude, exclude_emails)
    lead = creator.casefold() if creator else None
    return [
        names[key]
        for key in sorted(names, key=lambda key: (key != lead, -tally[key], key))
    ]


def with_maintainers(roster, maintainer_names):
    """Add each list's maintainers, in the order of the list."""
    maintainers = {}
    for group, names in roster.items():
        roles = {name.casefold() for name in maintainer_names[group]}
        maintainers[group] = [name for name in names if name.casefold() in roles]
    return roster | {"maintainers": maintainers}


def roster_text(roster):
    lines = [
        "# SPDX-License-Identifier: GPL-3.0-only",
        "# Written by tools/contributors.py from the public repositories.",
    ]
    for group in REPOSITORIES:
        lines.extend(("", f"{group} = ["))
        lines.extend(f"    {json.dumps(name)}," for name in roster[group])
        lines.append("]")
    lines.extend(("", "[maintainers]"))
    for group in REPOSITORIES:
        names = ", ".join(json.dumps(name) for name in roster["maintainers"][group])
        lines.append(f"{group} = [{names}]")
    return "\n".join(lines) + "\n"


def marked(names, maintainers):
    roles = {name.casefold() for name in maintainers}
    return [
        name + (" (Maintainer)" if name.casefold() in roles else "") for name in names
    ]


def write_contributors(path, names):
    """Replace the contributors line in a credits.toml, or add it after copyright."""
    text = path.read_text(encoding="utf-8")
    line = f"contributors = [{', '.join(json.dumps(n) for n in names)}]\n"
    if LINE.search(text):
        text = LINE.sub(lambda _: line, text, count=1)
    else:
        end = re.search(r"^copyright = \[.*\]\n", text, re.M).end()
        text = text[:end] + line + text[end:]
    path.write_text(text, encoding="utf-8")


def summary_text(revisions, unresolved):
    """The pull request body: the source commits, then any commit authors
    left out for having no GitHub account."""
    lines = [
        "Update the contributor lists from the public default branches.",
        "",
        "| Repository | Source commit |",
        "| --- | --- |",
    ]
    for repository, revision in revisions.items():
        url = f"https://github.com/{repository}/commit/{revision}"
        lines.append(f"| {repository} | [{revision[:8]}]({url}) |")
    if unresolved:
        lines += [
            "",
            "These commit authors have no GitHub account and are not listed. "
            "The author can add the email to their GitHub account, or a "
            "maintainer adds the login to `[manual]` in tools/contributors.toml.",
            "",
        ]
        for (repository, name, email), revision in sorted(unresolved.items()):
            url = f"https://github.com/{repository}/commit/{revision}"
            lines.append(f"- {name} <{email}> in [{revision[:8]}]({url})")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--summary",
        type=Path,
        required=True,
        help="where to write the pull request body",
    )
    args = parser.parse_args()
    config = tomllib.loads(CONFIG.read_text(encoding="utf-8"))

    # Everything is read before anything is written.
    revisions = {}
    roster = {}
    roles = {}
    missing = {}
    for group, repository in REPOSITORIES.items():
        revision = revisions[repository] = repository_tip(repository)
        unresolved = []
        roster[group] = ranked(
            commit_history(repository, revision),
            config["manual"].get(group, ()),
            config["exclude"],
            config["exclude_emails"],
            unresolved,
        )
        roles[group] = repository_maintainers(repository, roster[group])
        for name, email, commit in unresolved:
            missing.setdefault((repository, name, email), commit)
    roster = with_maintainers(roster, roles)
    ROSTER.write_text(roster_text(roster), encoding="utf-8")
    write_contributors(
        ROOT / "credits.toml",
        marked(roster["firmware"], roster["maintainers"]["firmware"]),
    )
    args.summary.write_text(summary_text(revisions, missing), encoding="utf-8")


if __name__ == "__main__":
    main()
