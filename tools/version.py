# SPDX-License-Identifier: GPL-3.0-only
"""Resolve firmware identity from the checked-out source."""

import re
import subprocess


def valid_version(value):
    number = r"(?:0|[1-9][0-9]*)"
    if not isinstance(value, str) or not re.fullmatch(
        rf"{number}\.{number}\.{number}(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?"
        r"(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?",
        value,
    ):
        return False
    prerelease = value.partition("+")[0].partition("-")[2]
    return all(
        not p.isdigit() or p == "0" or not p.startswith("0")
        for p in prerelease.split(".")
    )


def tag_version(tag):
    # Older installers look at every published vSemVer, even GitHub prereleases.
    name = tag.removeprefix("preview/")
    version = name.removeprefix("v")
    if version == name or not valid_version(version):
        return None
    if name != tag and "-" not in version.partition("+")[0]:
        return None
    return version


def identity(root, tag=None):
    def git(*args):
        return subprocess.check_output(
            ["git", "-C", str(root), *args], text=True
        ).strip()

    revision = git("rev-parse", "--short=8", "HEAD")
    dirty = bool(git("status", "--porcelain", "--untracked-files=normal"))
    tags = git("tag", "--points-at", "HEAD").splitlines()
    if tag is not None:
        if not tag_version(tag):
            raise ValueError(
                "Expected vSemVer or preview/vSemVer with a prerelease suffix"
            )
        if dirty or tag not in tags:
            raise ValueError("A release requires a clean checkout at the requested tag")
    elif not dirty:
        releases = [t for t in tags if tag_version(t)]
        if len(releases) > 1:
            raise ValueError("Multiple release tags at HEAD; select one with --tag")
        tag = next(iter(releases), None)
    revision += "-dirty" if dirty else ""
    return {
        "version": tag_version(tag) if tag else "0.0.0-dev+" + revision,
        "revision": revision,
    }
