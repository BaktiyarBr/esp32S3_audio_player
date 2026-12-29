#!/usr/bin/env python3
"""Host tests for tools/format_check.sh, on a small tree of their own.

Skipped where clang-format is not installed (the CI container has none).
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

PROJECT = Path(__file__).resolve().parents[2]
CLANG_FORMAT = os.environ.get("CLANG_FORMAT", "clang-format")

GOOD = "int main(void)\n{\n    return 0;\n}\n"
BAD = "int main( void ){\n  return 0;}\n"


@unittest.skipUnless(shutil.which(CLANG_FORMAT), "clang-format is needed")
class FormatCheck(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tree = Path(temp.name)
        (self.tree / "tools").mkdir()
        shutil.copy(PROJECT / "tools" / "format_check.sh", self.tree / "tools")
        for config in (".clang-format", ".clang-format-ignore"):
            shutil.copy(PROJECT / config, self.tree)
        self.write("main/good.c", GOOD)

    def write(self, name: str, text: str) -> Path:
        path = self.tree / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(text.encode())
        return path

    def check(self, *args: str, **env: str):
        return subprocess.run(["bash", str(self.tree / "tools" / "format_check.sh"), *args],
                              capture_output=True, text=True, check=False,
                              env={**os.environ, **env})

    def assert_names(self, *names: str) -> None:
        result = self.check()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        listed = [line.split(":")[0].strip() for line in result.stdout.splitlines()
                  if line.startswith("  ")]
        self.assertEqual(sorted(listed), sorted(names), result.stdout)

    def test_formatted_tree_passes(self) -> None:
        result = self.check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_bad_files_are_named_in_main_components_and_screens(self) -> None:
        names = ("main/bad.c", "components/aka_one/include/bad.h",
                 "components/screens/aka_screen_one/bad.c")
        for name in names:
            self.write(name, BAD)
        self.assert_names(*names)

    def test_crlf_is_reported(self) -> None:
        self.write("main/dos.c", GOOD.replace("\n", "\r\n"))
        self.assert_names("main/dos.c")
        self.assertIn("main/dos.c: CRLF", self.check().stdout)

    def test_missing_final_newline_is_reported(self) -> None:
        self.write("main/cut.c", GOOD.rstrip("\n"))
        self.assert_names("main/cut.c")

    def test_vendored_and_other_folders_are_left_alone(self) -> None:
        self.write("components/aka_codec_aac/faad2/libfaad/theirs.c", BAD)
        self.write("components/aka_codec_aac/host_tests/support/vectors.h", BAD)
        self.write("components/fatfs/src/theirs.c", BAD)
        result = self.check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_fix_formats_and_moves_only_white_space(self) -> None:
        bad = self.write("main/bad.c", BAD)
        theirs = self.write("components/aka_codec_aac/faad2/theirs.c", BAD)
        self.assertEqual(self.check("--fix").returncode, 0)
        self.assertEqual(self.check().returncode, 0)
        self.assertEqual("".join(bad.read_text().split()), "".join(BAD.split()))
        self.assertEqual(theirs.read_text(), BAD)

    def test_missing_clang_format_is_not_a_pass(self) -> None:
        result = self.check(CLANG_FORMAT=str(self.tree / "no-such-program"))
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)

    def test_failing_clang_format_is_not_a_pass(self) -> None:
        broken = self.write("broken.sh", "#!/bin/sh\n[ \"$1\" = --version ] || exit 1\n")
        broken.chmod(0o755)
        for args in ((), ("--fix",)):
            with self.subTest(args=args):
                result = self.check(*args, CLANG_FORMAT=str(broken))
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)

    def test_unknown_argument(self) -> None:
        self.assertEqual(self.check("--nope").returncode, 2)


if __name__ == "__main__":
    unittest.main()
