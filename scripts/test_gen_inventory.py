"""Tests for the verified/unconfirmed split of the compatibility matrix."""
import json
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

GEN = Path(__file__).resolve().with_name("gen-inventory.py")
gen = runpy.run_path(str(GEN))
is_verified = gen["is_verified"]
split_firmwares = gen["split_firmwares"]
tested_models_block = gen["tested_models_block"]
parse_contributor = gen["parse_contributor"]
contributors = gen["contributors"]
contributors_block = gen["contributors_block"]


def row(model="TV1", firmware="09.Q01", tested_by=None, **capabilities):
    return {
        "id": firmware,
        "model": model,
        "region": "EU_A",
        "soc": "MTK9602",
        "vidaa_os": "U09.60",
        "transport_protocol": "3290",
        "browser": "Chromium 111",
        "tested_by": ["gh:fixture"] if tested_by is None else tested_by,
        "capabilities": capabilities,
    }


class ClassificationTests(unittest.TestCase):
    def test_confirmed_result_verifies_the_row(self):
        self.assertTrue(is_verified(row(pairing="working")))
        self.assertTrue(is_verified(row(root="achieved")))
        self.assertTrue(is_verified(row(pairing="blocked", root="achieved")))

    def test_provisional_and_negative_results_do_not_verify(self):
        for status in ("untested", "trial", "partial", "blocked",
                       "gated", "closed", "open", "armed", "n-a"):
            with self.subTest(status=status):
                self.assertFalse(is_verified(row(root=status, launcher=status)))

    def test_notes_are_prose_not_a_capability(self):
        self.assertFalse(is_verified(row(notes="working")))

    def test_unknown_identity_is_unconfirmed(self):
        self.assertFalse(is_verified(row(model="?", root="achieved")))
        self.assertFalse(is_verified(row(model="", root="achieved")))
        self.assertFalse(is_verified(row(firmware="?", root="achieved")))
        self.assertFalse(is_verified(row(firmware="", root="achieved")))

    def test_self_flagged_identity_is_unconfirmed(self):
        self.assertFalse(is_verified(row(firmware="09.60V.Q0612 (build date unconfirmed)",
                                         pairing="working")))
        self.assertFalse(is_verified(row(model="VS1165_0400 (retail model unconfirmed)",
                                         pairing="working")))

    def test_split_keeps_inventory_order_and_covers_every_row(self):
        first = row(model="A", pairing="working")
        second = row(model="B", root="trial")
        third = row(model="C", root="achieved")
        verified, unconfirmed = split_firmwares([first, second, third])
        self.assertEqual([f["model"] for f in verified], ["A", "C"])
        self.assertEqual([f["model"] for f in unconfirmed], ["B"])


class MatrixBlockTests(unittest.TestCase):
    def test_block_renders_two_tables_with_counts(self):
        text = tested_models_block([row(model="VERIFIED-TV", pairing="working"),
                                    row(model="UNCONFIRMED-TV", root="trial")])
        self.assertIn("### Verified\n\n**1 build.**", text)
        self.assertIn("### Unconfirmed\n\n**1 build.**", text)
        self.assertEqual(text.count("| Model | Region |"), 2)
        self.assertLess(text.index("VERIFIED-TV"), text.index("### Unconfirmed"))
        self.assertLess(text.index("### Unconfirmed"), text.index("UNCONFIRMED-TV"))

    def test_empty_table_says_so(self):
        text = tested_models_block([row(pairing="working")])
        self.assertIn("### Unconfirmed\n\n**0 builds.**\n\n_No rows in this table._", text)
        self.assertIn("### Verified\n\n**1 build.**", text)

    def test_regeneration_keeps_the_hand_written_legend(self):
        text = ("Legend above\n\n<!-- INVENTORY:START -->\nstale row\n<!-- INVENTORY:END -->"
                "\n\nTail below\n")
        out = gen["replace_between"](text, *gen["MARK"], tested_models_block([row()]))
        self.assertTrue(out.startswith("Legend above\n\n<!-- INVENTORY:START -->\n### Verified"))
        self.assertTrue(out.endswith("<!-- INVENTORY:END -->\n\nTail below\n"))
        self.assertNotIn("stale row", out)

    def test_counts_sync_requires_every_marker(self):
        text = ("<!-- COUNT:BUILDS -->0<!-- /COUNT:BUILDS --> "
                "<!-- COUNT:VERIFIED -->0<!-- /COUNT:VERIFIED --> "
                "<!-- COUNT:GUIDES -->0<!-- /COUNT:GUIDES -->")
        synced = gen["sync_counts"](text, {"BUILDS": 7, "VERIFIED": 4, "GUIDES": 2})
        self.assertEqual(synced,
                         "<!-- COUNT:BUILDS -->7<!-- /COUNT:BUILDS --> "
                         "<!-- COUNT:VERIFIED -->4<!-- /COUNT:VERIFIED --> "
                         "<!-- COUNT:GUIDES -->2<!-- /COUNT:GUIDES -->")
        with self.assertRaises(ValueError):
            gen["sync_counts"]("no markers here", {"BUILDS": 7})


class ContributorIdentityTests(unittest.TestCase):
    """The `tested_by` spellings the inventory skill allows are one person each."""

    def identity(self, entry):
        return parse_contributor(entry)[0]

    def test_github_spellings_are_one_person(self):
        for entry in ("gh:alice", "github:alice", "@alice", "@Alice", "alice",
                      {"github": "alice"}, {"name": "@alice"},
                      {"name": "Alice", "url": "https://github.com/alice"},
                      "https://github.com/alice/"):
            with self.subTest(entry=entry):
                self.assertEqual(self.identity(entry), ("github", "alice"))

    def test_reddit_spellings_are_one_person(self):
        for entry in ("reddit:bob", "u/bob", "u/Bob", {"reddit": "bob"},
                      {"name": "u/bob"}, "https://reddit.com/user/bob",
                      "https://www.reddit.com/u/bob/"):
            with self.subTest(entry=entry):
                self.assertEqual(self.identity(entry), ("reddit", "bob"))

    def test_the_same_handle_on_two_platforms_is_two_people(self):
        self.assertNotEqual(self.identity("gh:dave"), self.identity("reddit:dave"))

    def test_anonymous_entries_merge_on_their_label(self):
        self.assertEqual(self.identity({"name": "unit owner"}),
                         self.identity({"name": "unit owner",
                                        "url": "https://example.invalid/report"}))
        self.assertNotEqual(self.identity({"name": "unit owner"}),
                            self.identity({"name": "LO (unit owner)"}))

    def test_label_is_the_rendering_the_matrix_uses(self):
        self.assertEqual(parse_contributor("gh:alice")[1],
                         "[@alice](https://github.com/alice)")
        self.assertEqual(parse_contributor("u/bob")[1],
                         "[u/bob](https://reddit.com/user/bob)")
        self.assertEqual(parse_contributor({"name": "n", "url": "https://x.invalid"})[1],
                         "[n](https://x.invalid)")
        self.assertEqual(parse_contributor({"name": "unit owner"})[1], "unit owner")


class ContributorsBlockTests(unittest.TestCase):
    def test_each_reporter_gets_one_row_with_the_builds_that_credit_them(self):
        text = contributors_block([
            row(model="A-TV", firmware="09.Q01", tested_by=["gh:alice"]),
            row(model="B-TV", firmware="09.Q02", tested_by=["gh:alice"]),
            row(model="C-TV", firmware="09.Q03", tested_by=["u/bob"]),
        ])
        self.assertIn("**2 reporters.**", text)
        self.assertIn("| [@alice](https://github.com/alice) | 2 | A-TV — 09.Q01; B-TV — 09.Q02 |", text)
        self.assertIn("| [u/bob](https://reddit.com/user/bob) | 1 | C-TV — 09.Q03 |", text)
        self.assertLess(text.index("alice"), text.index("bob"))

    def test_a_row_credits_a_person_once(self):
        people = contributors([row(tested_by=["gh:alice", "@alice"])])
        self.assertEqual(len(people), 1)
        self.assertEqual(len(people[0][2]), 1)

    def test_a_pipe_inside_a_model_stays_in_its_cell(self):
        text = contributors_block([row(model="A|B", tested_by=["gh:alice"])])
        self.assertIn("A\\|B — 09.Q01", text)

    def test_order_is_independent_of_input_order(self):
        rows = [row(model="A", firmware="09.Q01", tested_by=["gh:carol"]),
                row(model="B", firmware="09.Q02", tested_by=["gh:alice"]),
                row(model="C", firmware="09.Q03", tested_by=["gh:bob"]),
                row(model="D", firmware="09.Q04", tested_by=["gh:alice"]),
                row(model="E", firmware="09.Q05", tested_by=[{"name": "unit owner"}]),
                row(model="F", firmware="09.Q06", tested_by=["@alice"])]
        forward = [(label, [build["model"] for build in builds])
                   for _identity, label, builds in contributors(rows)]
        backward = [(label, [build["model"] for build in builds])
                    for _identity, label, builds in contributors(list(reversed(rows)))]
        self.assertEqual(forward, backward)
        self.assertEqual(forward[0], ("[@alice](https://github.com/alice)", ["B", "D", "F"]))
        self.assertEqual(forward[-1][0], "unit owner")

    def test_a_second_spelling_of_one_person_adds_no_row(self):
        rows = [row(model="A", firmware="09.Q01", tested_by=["gh:alice"]),
                row(model="B", firmware="09.Q02", tested_by=["@alice"]),
                row(model="C", firmware="09.Q03", tested_by=["@Alice"])]
        people = contributors(rows)
        self.assertEqual(len(people), 1)
        # the spelling most reports use wins, so display never depends on order
        self.assertEqual(people[0][1], "[@alice](https://github.com/alice)")
        self.assertEqual([build["model"] for build in people[0][2]], ["A", "B", "C"])

    def test_anonymous_placeholders_rank_after_named_reporters(self):
        text = contributors_block([
            row(model="A", firmware="09.Q01", tested_by=[{"name": "unit owner"}]),
            row(model="B", firmware="09.Q02", tested_by=[{"name": "unit owner"}]),
            row(model="C", firmware="09.Q03", tested_by=["gh:alice"]),
        ])
        self.assertLess(text.index("[@alice]"), text.index("unit owner"))


class CommandLineTests(unittest.TestCase):
    """End-to-end: regenerate a fixture tree, then prove --check catches drift."""

    FIXTURE_INVENTORY = {
        "$comment": "test fixture",
        "capabilities": {"pairing": "pairing", "root": "root"},
        "firmwares": [
            {"id": "09.Q01", "model": "VERIFIED-TV", "region": "EU", "soc": "MTK9602",
             "vidaa_os": "U09.60", "transport_protocol": "3290", "browser": "Chromium 111",
             "tested_by": ["gh:fixture"], "capabilities": {"pairing": "working", "root": "achieved"}},
            {"id": "09.Q02", "model": "UNCONFIRMED-TV", "region": "EU", "soc": "MTK9602",
             "vidaa_os": "U09.60", "transport_protocol": "?", "browser": "?",
             "tested_by": ["gh:fixture"], "capabilities": {"pairing": "untested", "root": "trial"}},
        ],
    }
    FIXTURE_README = """# fixture

Reported **<!-- COUNT:BUILDS -->0<!-- /COUNT:BUILDS --> builds**,
**<!-- COUNT:VERIFIED -->0<!-- /COUNT:VERIFIED --> of them verified**, and
**<!-- COUNT:GUIDES -->0<!-- /COUNT:GUIDES --> guides**.
"""
    FIXTURE_TESTED = """# Tested models

The classification legend stays hand written.

<!-- INVENTORY:START -->
<!-- INVENTORY:END -->

## What each token means

<!-- INVENTORY_DETAIL:START -->
<!-- INVENTORY_DETAIL:END -->
"""
    FIXTURE_PLAYBOOK = """# Playbook

<!-- INVENTORY:START -->
<!-- INVENTORY:END -->
"""
    FIXTURE_CONTRIBUTORS = """# Contributors

## Maintainers

| Maintainer | Focus |
| --- | --- |
| [@maintainer](https://github.com/maintainer) | the hand curated part |

## Model reporters

<!-- CONTRIBUTORS:START -->
<!-- CONTRIBUTORS:END -->
"""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="gen-inventory-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        (self.tmp / "docs" / "research").mkdir(parents=True)
        (self.tmp / "scripts").mkdir()
        shutil.copyfile(GEN, self.tmp / "scripts" / "gen-inventory.py")
        self.script = self.tmp / "scripts" / "gen-inventory.py"
        self.write("docs/research/inventory.json", json.dumps(self.FIXTURE_INVENTORY, indent=2) + "\n")
        self.write("README.md", self.FIXTURE_README)
        self.write("docs/research/TESTED-MODELS.md", self.FIXTURE_TESTED)
        self.write("docs/research/10-patched-firmware-playbook.md", self.FIXTURE_PLAYBOOK)
        self.write("CONTRIBUTORS.md", self.FIXTURE_CONTRIBUTORS)

    def write(self, rel, text):
        (self.tmp / rel).write_text(text, encoding="utf-8")

    def read(self, rel):
        return (self.tmp / rel).read_text(encoding="utf-8")

    def run_script(self, *args):
        return subprocess.run([sys.executable, str(self.script), *args],
                              cwd=self.tmp, capture_output=True, text=True)

    def test_regenerate_then_check_is_clean(self):
        regenerated = self.run_script()
        self.assertEqual(regenerated.returncode, 0, regenerated.stderr)
        self.assertIn("regenerated", regenerated.stdout)

        tested = self.read("docs/research/TESTED-MODELS.md")
        self.assertIn("### Verified\n\n**1 build.**", tested)
        self.assertIn("### Unconfirmed\n\n**1 build.**", tested)
        self.assertIn("VERIFIED-TV", tested)
        self.assertIn("The classification legend stays hand written.", tested)

        readme = self.read("README.md")
        self.assertIn("<!-- COUNT:BUILDS -->2<!-- /COUNT:BUILDS -->", readme)
        self.assertIn("<!-- COUNT:VERIFIED -->1<!-- /COUNT:VERIFIED -->", readme)

        contributors_md = self.read("CONTRIBUTORS.md")
        self.assertIn("**1 reporter.**", contributors_md)
        self.assertIn("| [@fixture](https://github.com/fixture) | 2 | "
                      "UNCONFIRMED-TV — 09.Q02; VERIFIED-TV — 09.Q01 |", contributors_md)
        self.assertIn("| [@maintainer](https://github.com/maintainer) | the hand curated part |",
                      contributors_md)

        checked = self.run_script("--check")
        self.assertEqual(checked.returncode, 0, checked.stdout + checked.stderr)
        self.assertIn("up to date", checked.stdout)

    def test_check_fails_on_a_hand_edited_table(self):
        self.assertEqual(self.run_script().returncode, 0)
        tested = self.read("docs/research/TESTED-MODELS.md")
        self.write("docs/research/TESTED-MODELS.md", tested.replace("**1 build.**", "**9 builds.**", 1))

        stale = self.run_script("--check")
        self.assertEqual(stale.returncode, 1)
        self.assertIn("OUT OF DATE", stale.stdout)
        self.assertIn("docs/research/TESTED-MODELS.md", stale.stdout)

        self.assertEqual(self.run_script().returncode, 0)
        self.assertEqual(self.run_script("--check").returncode, 0)

    def test_check_fails_on_a_stale_readme_count(self):
        self.assertEqual(self.run_script().returncode, 0)
        readme = self.read("README.md")
        self.write("README.md", readme.replace(
            "<!-- COUNT:VERIFIED -->1<!-- /COUNT:VERIFIED -->",
            "<!-- COUNT:VERIFIED -->0<!-- /COUNT:VERIFIED -->"))

        stale = self.run_script("--check")
        self.assertEqual(stale.returncode, 1)
        self.assertIn("README.md", stale.stdout)

    def test_check_fails_on_a_hand_edited_contributor_row(self):
        self.assertEqual(self.run_script().returncode, 0)
        contributors_md = self.read("CONTRIBUTORS.md")
        self.write("CONTRIBUTORS.md", contributors_md.replace("| 2 |", "| 1 |", 1))

        stale = self.run_script("--check")
        self.assertEqual(stale.returncode, 1)
        self.assertIn("CONTRIBUTORS.md", stale.stdout)

        self.assertEqual(self.run_script().returncode, 0)
        self.assertEqual(self.run_script("--check").returncode, 0)

    def test_missing_contributor_markers_fail_cleanly_and_write_nothing(self):
        self.write("CONTRIBUTORS.md", "# Contributors\n\nNo markers here.\n")

        failed = self.run_script("--check")
        self.assertEqual(failed.returncode, 1)
        self.assertIn("CONTRIBUTORS:START", failed.stderr)
        self.assertNotIn("Traceback", failed.stderr)
        self.assertIn("<!-- COUNT:BUILDS -->0<!-- /COUNT:BUILDS -->", self.read("README.md"))


if __name__ == "__main__":
    unittest.main()
