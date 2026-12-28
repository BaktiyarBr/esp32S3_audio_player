#!/usr/bin/env python3
"""Host tests for tools/check_licenses.py."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.dont_write_bytecode = True
TOOLS = Path(__file__).resolve().parents[2] / "tools"
sys.path.insert(0, str(TOOLS))

import check_licenses  # noqa: E402

HEADER = "| Name | Where | Version or commit | Licence | Link |\n|---|---|---|---|---|\n"
LOCK = """dependencies:
  espressif/mdns:
    component_hash: 0000
    dependencies:
    - name: idf
      version: '>=5.0'
    source:
      type: service
    version: 1.16.1
  idf:
    source:
      type: idf
    version: 6.1.0
direct_dependencies:
- espressif/mdns
manifest_hash: 0000
version: 3.0.0
"""


def row(where: str, licence: str = "GPL-3.0", version: str = "this repository") -> str:
    return f"| part | {where} | {version} | {licence} | link |\n"


GOOD_ROWS = (
    row("`components/aka_one`, `components/screens/aka_screen_one`")
    + row("`components/aka_one/vendor`", "MIT", "1.0")
    + row("`registry:espressif/mdns`", "Apache-2.0", "1.16.1")
    + row("`registry:idf`", "Apache-2.0", "6.1.0 (tag v6.1)")
)


class CheckLicenses(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        project = self.root / "firmware" / "aka_walkman"
        for folder in ("components/aka_one/vendor", "components/screens/aka_screen_one"):
            (project / folder).mkdir(parents=True)
        self.project = project
        (project / "dependencies.lock").write_text(LOCK, encoding="utf-8")
        self.notices(GOOD_ROWS)

    def notices(self, rows: str) -> None:
        (self.root / "THIRD-PARTY-NOTICES.md").write_text(HEADER + rows, encoding="utf-8")

    def run_check(self):
        return subprocess.run(
            [sys.executable, str(TOOLS / "check_licenses.py"), "--root", str(self.root)],
            capture_output=True, text=True, check=False)

    def assert_fails(self, *expected: str) -> None:
        result = self.run_check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        for text in expected:
            self.assertIn(text, result.stderr)

    def test_passes_when_everything_has_an_entry(self) -> None:
        result = self.run_check()
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_new_component_without_entry_is_named(self) -> None:
        (self.project / "components" / "aka_tmp").mkdir()
        self.assert_fails("components/aka_tmp: no entry")

    def test_new_screen_without_entry_is_named(self) -> None:
        (self.project / "components" / "screens" / "aka_screen_tmp").mkdir()
        self.assert_fails("components/screens/aka_screen_tmp: no entry")

    def test_folder_with_a_licence_file_needs_its_own_entry(self) -> None:
        other = self.project / "components" / "aka_one" / "otherlib"
        other.mkdir()
        (other / "COPYING").write_text("licence", encoding="utf-8")
        self.assert_fails("components/aka_one/otherlib: no entry")

    def test_licence_that_cannot_be_combined_fails(self) -> None:
        for licence in ("GPL-2.0-only", "CC-BY-NC-SA-4.0", "none", "MIT AND Proprietary"):
            with self.subTest(licence=licence):
                self.notices(GOOD_ROWS.replace("| MIT |", f"| {licence} |"))
                self.assert_fails(licence)

    def test_licence_expressions(self) -> None:
        allowed = check_licenses.licence_allowed
        self.assertTrue(allowed("Apache-2.0 OR GPL-2.0-only"))
        self.assertTrue(allowed("LGPL-2.1-or-later AND GPL-2.0-or-later"))
        self.assertTrue(allowed("GPL-3.0-or-later WITH GCC-exception-3.1"))
        self.assertFalse(allowed("MIT AND GPL-2.0-only"))
        self.assertFalse(allowed(""))

    def test_licence_expressions_with_parentheses(self) -> None:
        allowed = check_licenses.licence_allowed
        self.assertFalse(allowed("GPL-2.0-only AND (MIT OR Apache-2.0)"))
        self.assertFalse(allowed("(MIT OR Apache-2.0) AND GPL-2.0-only"))
        self.assertFalse(allowed("MIT AND (GPL-2.0-only OR Proprietary)"))
        self.assertTrue(allowed("Apache-2.0 AND (MIT OR GPL-2.0-only)"))
        self.assertTrue(allowed("(MIT AND ISC) OR GPL-2.0-only"))

    def test_text_that_is_no_licence_expression_fails(self) -> None:
        for text in ("(MIT", "MIT)", "MIT OR", "AND MIT", "MIT Proprietary", "MIT WITH", "()",
                     "MIT OR )", "MIT OR OR", "MIT OR AND", "MIT OR WITH", "MIT WITH (",
                     "MIT WITH OR"):
            with self.subTest(text=text):
                self.assertFalse(check_licenses.licence_allowed(text))

    def test_managed_component_without_entry_is_named(self) -> None:
        self.notices(GOOD_ROWS.replace("`registry:espressif/mdns`", "elsewhere"))
        self.assert_fails("espressif/mdns", "no entry")

    def test_other_version_than_locked_fails(self) -> None:
        for stated in ("1.16.10", "1.16", "11.16.1"):
            with self.subTest(stated=stated):
                self.notices(GOOD_ROWS.replace("| 1.16.1 |", f"| {stated} |"))
                self.assert_fails("espressif/mdns", "1.16.1")

    def test_closed_codec_in_any_lock_fails(self) -> None:
        other = self.root / "firmware" / "recovery"
        other.mkdir()
        (other / "dependencies.lock").write_text(
            "dependencies:\n  espressif/esp_audio_codec:\n    version: 2.0.0\n",
            encoding="utf-8")
        self.assert_fails("esp_audio_codec is closed")

    def test_entry_for_a_folder_that_is_gone_fails(self) -> None:
        self.notices(GOOD_ROWS + row("`components/aka_gone`"))
        self.assert_fails("components/aka_gone", "no such folder")

    def test_submodule_needs_an_entry_with_its_commit(self) -> None:
        (self.root / ".gitmodules").write_text(
            '[submodule "x"]\n\tpath = firmware/aka_walkman/third_party/x\n', encoding="utf-8")
        (self.project / "third_party" / "x").mkdir(parents=True)
        self.assert_fails("third_party/x: submodule without an entry")

    def test_missing_notices_fails(self) -> None:
        (self.root / "THIRD-PARTY-NOTICES.md").unlink()
        self.assert_fails("THIRD-PARTY-NOTICES.md")

    def test_broken_row_fails(self) -> None:
        self.notices(GOOD_ROWS + "| part | `components/aka_one` |\n")
        self.assert_fails("does not have 5 cells")

    def test_the_repository_itself_passes(self) -> None:
        result = subprocess.run([sys.executable, str(TOOLS / "check_licenses.py")],
                                capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
