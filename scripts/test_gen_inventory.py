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


def row(model="TV1", firmware="09.Q01", **capabilities):
    return {
        "id": firmware,
        "model": model,
        "region": "EU_A",
        "soc": "MTK9602",
        "vidaa_os": "U09.60",
        "transport_protocol": "3290",
        "browser": "Chromium 111",
        "tested_by": ["gh:fixture"],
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


if __name__ == "__main__":
    unittest.main()
