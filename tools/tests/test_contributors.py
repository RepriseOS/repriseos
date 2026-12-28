# SPDX-License-Identifier: GPL-3.0-only

import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import tomllib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import contributors
from recipe import rvx_texts


def author(name, email, login=None):
    return {"name": name, "email": email, "user": {"login": login} if login else None}


def commit(oid, *authors, merge=False):
    return {
        "oid": oid,
        "parents": {"totalCount": 2 if merge else 1},
        "authors": {"nodes": list(authors)},
    }


def page(*commits):
    return {"data": {"repository": {"object": {"history": {"nodes": list(commits)}}}}}


class RankTests(unittest.TestCase):
    def test_accounts_by_commits_with_manual_names_behind(self):
        commits = [
            commit(
                "a1",
                author("Alice Smith", "alice@example.test", "Alice"),
                author("Casey", "casey@example.test", "casey"),
                author("Credits", "credits@example.test", "credits[bot]"),
                author("Claude", "noreply@anthropic.com"),
                author("Copilot", "copilot@example.test", "Copilot"),
                author("aider (gpt-5.4)", "aider@aider.chat"),
                author("Cursor Agent", "cursoragent@cursor.com", "cursor-user"),
            ),
            commit("a2", author("A. Smith", "alice@work.test", "Alice")),
            commit(
                "a3",
                author("Alice", "alice@example.test", "Alice"),
                author("Alice", "alice@example.test", "Alice"),
            ),
            commit("m1", author("Merger", "m@example.test", "Merger"), merge=True),
            commit(
                "b1",
                author(
                    "dependabot[bot]",
                    "49699333+dependabot[bot]@users.noreply.github.com",
                ),
            ),
            commit("u1", author("Unlinked", "person@example.test")),
        ]
        unresolved = []

        names = contributors.ranked(
            commits,
            ["alice", "Older"],
            ["claude", "copilot", "dependabot"],
            ["aider@aider.chat", "CursorAgent@cursor.com"],
            unresolved,
        )

        # Alice: three commits and the manual entry; the commit spelling wins.
        self.assertEqual(names, ["Alice", "casey", "Older"])
        self.assertEqual(unresolved, [("Unlinked", "person@example.test", "u1")])

    def test_the_first_commits_author_leads(self):
        alice = author("Alice", "a@example.test", "Alice")
        bob = author("Bob", "b@example.test", "bob")
        # The newest commit comes first.
        commits = [commit("c3", bob), commit("c2", bob), commit("c1", alice, bob)]
        self.assertEqual(contributors.ranked(commits, [], [], [], []), ["Alice", "bob"])
        # Without an account to lead, commits decide.
        self.assertEqual(contributors.ranked(commits, [], ["alice"], [], []), ["bob"])

    def test_commit_history_reads_every_page_from_the_pinned_tip(self):
        pages = [page(commit("tip"), commit("p1")), page(commit("p2"))]
        with patch.object(contributors, "api", return_value=pages) as api:
            commits = contributors.commit_history("RepriseOS/repriseos", "tip")
        self.assertEqual([c["oid"] for c in commits], ["tip", "p1", "p2"])
        self.assertIn("oid=tip", api.call_args.args)
        self.assertNotIn("path=nes", api.call_args.args)

        with patch.object(
            contributors, "api", return_value=[page(commit("n1"))]
        ) as api:
            contributors.commit_history("RepriseOS/repriseos", "tip", "nes")
        self.assertIn("path=nes", api.call_args.args)

    def test_a_moved_or_missing_tip_is_an_error(self):
        for pages in ([page(commit("other"))], [{"data": {"repository": None}}]):
            with (
                self.subTest(pages=pages),
                patch.object(contributors, "api", return_value=pages),
                self.assertRaises(ValueError),
            ):
                contributors.commit_history("RepriseOS/repriseos", "tip")


class RosterTests(unittest.TestCase):
    def test_maintainers_keep_the_order_of_the_list(self):
        roster = {"firmware": ["Alice", "lgreitis", "Zed", "bob"]}
        roles = {"firmware": ["ZED", "BOB", "Private-only"]}

        ordered = contributors.with_maintainers(roster, roles)

        self.assertEqual(ordered["firmware"], roster["firmware"])
        self.assertEqual(ordered["maintainers"], {"firmware": ["Zed", "bob"]})

    def test_roster_text_round_trips(self):
        roster = {group: [] for group in contributors.REPOSITORIES}
        roster["firmware"] = ["lgreitis", 'B "b"']
        ordered = contributors.with_maintainers(
            roster,
            {"firmware": ["lgreitis"]}
            | {group: [] for group in contributors.REPOSITORIES if group != "firmware"},
        )
        self.assertEqual(tomllib.loads(contributors.roster_text(ordered)), ordered)

    def test_effective_access_once_per_contributor(self):
        records = [
            {"permission": "admin"},
            {"permission": "write", "role_name": "maintain"},
            {"permission": "none"},
            {"permission": "read"},
            {"permission": "write"},
        ]
        names = ["Writer", "reader", "Maintainer", "Admin", "ADMIN", "other"]
        with patch.object(contributors, "api", side_effect=records) as api:
            roles = contributors.repository_maintainers("org/repo", names)
        self.assertEqual(roles, {"admin", "maintainer", "writer"})
        self.assertEqual(api.call_count, 5)
        api.assert_any_call("repos/org/repo/collaborators/admin/permission")

    def test_incomplete_permission_data_is_an_error(self):
        for response in ([], {}, {"permission": "unknown"}):
            with (
                self.subTest(response=response),
                patch.object(contributors, "api", return_value=response),
                self.assertRaisesRegex(ValueError, "incomplete permission"),
            ):
                contributors.repository_maintainers("org/repo", ["Admin"])

    def test_a_failed_read_writes_nothing(self):
        with tempfile.TemporaryDirectory() as folder:
            summary = Path(folder) / "summary.md"
            before = contributors.ROSTER.read_text()
            with (
                patch.object(contributors, "repository_tip", return_value="tip"),
                patch.object(contributors, "commit_history", return_value=[]),
                patch.object(
                    contributors,
                    "repository_maintainers",
                    side_effect=(["one"], ["two"], PermissionError("denied")),
                ),
                patch.object(sys, "argv", ["contributors", "--summary", str(summary)]),
                self.assertRaises(PermissionError),
            ):
                contributors.main()
            self.assertEqual(contributors.ROSTER.read_text(), before)
            self.assertFalse(summary.exists())

    def test_summary_lists_authors_without_an_account(self):
        text = contributors.summary_text(
            {"RepriseOS/repriseos": "a" * 40},
            {("RepriseOS/repriseos", "Unlinked", "person@example.test"): "b" * 40},
        )
        self.assertIn(
            "[aaaaaaaa](https://github.com/RepriseOS/repriseos/commit/"
            + "a" * 40
            + ")",
            text,
        )
        self.assertIn("- Unlinked <person@example.test> in [bbbbbbbb]", text)
        self.assertNotIn("no GitHub account", contributors.summary_text({}, {}))

    def test_runtime_credits_read_the_roster(self):
        roster = tomllib.loads(contributors.ROSTER.read_text())
        texts = rvx_texts.catalog(contributors.ROOT / "core")

        for table in (texts.english, texts.languages["de"]):
            for group in ("firmware", "installer"):
                self.assertEqual(
                    table[f"info_{group}_contributors"].splitlines(),
                    contributors.marked(roster[group], roster["maintainers"][group]),
                )
            self.assertIn("info_installer_contributors_title", table)
        self.assertIn("info_installer_contributors", texts.keys)

    def test_contributors_line_replaced_or_added_after_copyright(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "credits.toml"
            path.write_text('name = "x"\ncopyright = ["2026 A"]\nlicense = "MIT"\n')
            contributors.write_contributors(path, ["Alice", 'B "b"'])
            self.assertEqual(
                path.read_text(),
                'name = "x"\ncopyright = ["2026 A"]\n'
                'contributors = ["Alice", "B \\"b\\""]\nlicense = "MIT"\n',
            )
            contributors.write_contributors(path, ["Casey"])
            self.assertEqual(
                path.read_text(),
                'name = "x"\ncopyright = ["2026 A"]\n'
                'contributors = ["Casey"]\nlicense = "MIT"\n',
            )


if __name__ == "__main__":
    unittest.main()
