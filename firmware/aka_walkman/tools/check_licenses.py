#!/usr/bin/env python3
"""Check that THIRD-PARTY-NOTICES.md covers everything the firmware is built from.

    check_licenses.py [--root <repository>]

Exit 0 when it does, 1 with one line per problem when it does not:

- a folder under components/ (screens included) without an entry,
- a folder with its own licence file, or called vendor, without an entry,
- a managed component of a dependencies.lock or a git submodule without an entry,
  or with an entry that names another version or commit,
- an entry whose licence is not on the allow-list below,
- an entry for a folder that is gone,
- esp_audio_codec in a dependencies.lock.

The entries are the rows of the tables in THIRD-PARTY-NOTICES.md whose header is
"| Name | Where | Version or commit | Licence | Link |". "Where" holds one or
more paths in backticks, relative to firmware/aka_walkman, or `registry:<name>`
for a component of the registry (`registry:idf` for ESP-IDF itself).
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

NOTICES = "THIRD-PARTY-NOTICES.md"
PROJECT = Path("firmware/aka_walkman")
HEADER = ("name", "where", "version or commit", "licence", "link")
FORBIDDEN = "esp_audio_codec"

# Licences that code in a GPL-3.0 firmware may have (SPDX identifiers).
# GPL-2.0-only is deliberately not here: it cannot be combined with GPL-3.0.
ALLOWED = frozenset({
    "0BSD", "Apache-2.0", "BSD-1-Clause", "BSD-2-Clause", "BSD-3-Clause", "CC0-1.0",
    "GPL-2.0-or-later", "GPL-3.0", "GPL-3.0-only", "GPL-3.0-or-later", "ISC",
    "LGPL-2.1-only", "LGPL-2.1-or-later", "LGPL-3.0-or-later", "MIT", "MIT-0",
    "Unlicense", "Zlib",
    # FatFs: a one-clause BSD licence in the file header.
    "LicenseRef-FatFs",
    # Files their authors put in the public domain.
    "LicenseRef-Public-Domain",
})

# Parts of the image that NO licence covers. They are not allowed by the list
# above; they are let through by name, so that the check can still find new
# problems, and are reported on every run. See docs/licensing.md before you give
# the firmware to anyone.
NO_LICENCE = {
    "third_party/airplay-esp32/main/rtsp/rtsp_rsa.c": "Apple's AirPlay RSA key",
    "third_party/airplay-esp32/main/rtsp/rtsp_fairplay.c": "Apple's FairPlay response tables",
}

# Words of an SPDX expression that are never the name of a licence or exception.
OPERATORS = frozenset({"(", ")", "AND", "OR", "WITH"})

LICENCE_FILE = re.compile(r"^(LICEN[CS]E|COPYING)([._-].*)?$", re.IGNORECASE)


class Entry(NamedTuple):
    name: str
    where: "tuple[str, ...]"
    version: str
    licence: str


def parse_notices(text: str) -> "list[Entry]":
    entries, in_table = [], False
    for line in text.splitlines():
        line = line.strip()
        if not line.startswith("|"):
            in_table = False
            continue
        cells = [cell.strip() for cell in line.strip("|").split("|")]
        if tuple(cell.lower() for cell in cells) == HEADER:
            in_table = True
        elif in_table and not all(set(cell) <= set("-: ") for cell in cells):
            if len(cells) != len(HEADER):
                raise ValueError(f"{NOTICES}: a row does not have {len(HEADER)} cells: {line}")
            name, where, version, licence, link = cells
            if not (name and version and licence and link):
                raise ValueError(f"{NOTICES}: a row has an empty cell: {line}")
            entries.append(Entry(name, tuple(re.findall(r"`([^`]+)`", where)), version, licence))
    return entries


def licence_allowed(expression: str) -> bool:
    """True for an SPDX expression that the allow-list permits: one side of OR,
    every side of AND, parentheses first. Text that is no expression is not."""
    tokens = re.findall(r"[()]|[^\s()]+", expression)

    def choice(at: int) -> "tuple[bool, int]":
        allowed, at = every(at)
        while tokens[at:at + 1] == ["OR"]:
            other, at = every(at + 1)
            allowed = allowed or other
        return allowed, at

    def every(at: int) -> "tuple[bool, int]":
        allowed, at = term(at)
        while tokens[at:at + 1] == ["AND"]:
            other, at = term(at + 1)
            allowed = allowed and other
        return allowed, at

    def term(at: int) -> "tuple[bool, int]":
        if at >= len(tokens):
            raise ValueError("a licence is missing")
        if tokens[at] == "(":
            allowed, at = choice(at + 1)
            if tokens[at:at + 1] != [")"]:
                raise ValueError("a parenthesis is not closed")
            return allowed, at + 1
        if tokens[at] in OPERATORS:
            raise ValueError("a licence is missing")
        allowed, at = tokens[at] in ALLOWED, at + 1
        if tokens[at:at + 1] != ["WITH"]:
            return allowed, at
        if at + 1 >= len(tokens) or tokens[at + 1] in OPERATORS:
            raise ValueError("an exception is missing")
        # An exception only adds permissions to the licence it follows.
        return allowed, at + 2

    try:
        allowed, end = choice(0)
    except ValueError:
        return False
    return allowed and end == len(tokens)


def component_dirs(project: Path) -> "list[str]":
    components = project / "components"
    found = []
    for folder in (components, components / "screens"):
        if folder.is_dir():
            found += [child.relative_to(project).as_posix() for child in folder.iterdir()
                      if child.is_dir() and child != components / "screens"]
    return sorted(found)


def vendored_dirs(project: Path) -> "list[str]":
    """Folders inside components that carry someone else's licence."""
    found = set()
    for path in (project / "components").rglob("*"):
        relative = path.relative_to(project)
        if "host_tests" in relative.parts:
            continue
        if path.is_file() and LICENCE_FILE.match(path.name):
            found.add(relative.parent.as_posix())
        elif path.is_dir() and path.name == "vendor":
            found.add(relative.as_posix())
    return sorted(found)


def locked_components(lock: Path) -> "dict[str, str]":
    """Name and version of every dependency of a dependencies.lock."""
    locked, name, inside = {}, None, False
    for line in lock.read_text(encoding="utf-8").splitlines():
        if line and not line.startswith(" "):
            inside = line.rstrip() == "dependencies:"
        elif inside and re.match(r"  \S.*:\s*$", line):
            name = line.strip().rstrip(":")
            locked[name] = ""
        elif inside and name and (match := re.match(r"    version:\s*(\S+)", line)):
            locked[name] = match.group(1).strip("'\"")
    return locked


def submodules(root: Path) -> "dict[str, str]":
    """Path and pinned commit ("" outside git) of every git submodule."""
    modules = root / ".gitmodules"
    if not modules.is_file():
        return {}
    found = {}
    for path in re.findall(r"^\s*path\s*=\s*(\S+)", modules.read_text(encoding="utf-8"), re.M):
        try:
            listed = subprocess.run(["git", "-C", str(root), "ls-files", "-s", "--", path],
                                    capture_output=True, text=True, check=False).stdout.split()
        except OSError:
            listed = []
        found[path] = listed[1] if len(listed) > 1 and listed[0] == "160000" else ""
    return found


def names_version(cell: str, version: str) -> bool:
    """True when the cell names exactly this version (1.2 is not 1.23)."""
    return re.search(rf"(?<![\w.~]){re.escape(version)}(?![\w.~])", cell) is not None


def check_dependencies(root: Path, where: "dict[str, Entry]") -> "list[str]":
    problems = []
    for lock in sorted((root / "firmware").glob("*/dependencies.lock")):
        shown = lock.relative_to(root).as_posix()
        if FORBIDDEN in lock.read_text(encoding="utf-8"):
            problems.append(f"{shown}: {FORBIDDEN} is closed and must not be used")
        for name, version in locked_components(lock).items():
            entry = where.get(f"registry:{name}")
            if entry is None:
                problems.append(f"{name} ({shown}): no entry in {NOTICES}")
            elif not names_version(entry.version, version):
                problems.append(f"{name}: {shown} has version {version}, "
                                f"{NOTICES} says {entry.version}")
    for path, commit in submodules(root).items():
        relative = Path(path).relative_to(PROJECT).as_posix() \
            if Path(path).is_relative_to(PROJECT) else path
        entry = where.get(relative)
        if entry is None:
            problems.append(f"{relative}: submodule without an entry in {NOTICES}")
        elif commit and commit not in entry.version:
            problems.append(f"{relative}: the submodule is at {commit}, "
                            f"{NOTICES} says {entry.version}")
    return problems


def check(root: Path) -> "list[str]":
    project = root / PROJECT
    entries = parse_notices((root / NOTICES).read_text(encoding="utf-8"))
    if not entries:
        return [f"{NOTICES}: no table with the header | {' | '.join(HEADER)} |"]
    where = {path: entry for entry in entries for path in entry.where}

    problems = [f"{folder}: no entry in {NOTICES}"
                for folder in sorted({*component_dirs(project), *vendored_dirs(project)})
                if folder not in where]
    problems += [f"{entry.name}: licence '{entry.licence}' is not on the allow-list "
                 "(not GPL-3.0 compatible, or unknown)"
                 for entry in entries if not licence_allowed(entry.licence)]
    problems += [f"{path}: listed in {NOTICES}, but there is no such folder"
                 for path in where
                 if path.startswith(("components/", "third_party/"))
                 and not (project / path).exists()]
    return problems + check_dependencies(root, where)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[3],
                        help="the repository (default: the one this script is in)")
    root = parser.parse_args().root.resolve()
    try:
        problems = check(root)
    except (OSError, ValueError) as error:
        print(f"check_licenses: {error}", file=sys.stderr)
        return 1
    for path, what in NO_LICENCE.items():
        if (root / PROJECT / path).exists():
            print(f"check_licenses: warning: no licence covers {what} ({path}); "
                  "see docs/licensing.md", file=sys.stderr)
    for problem in problems:
        print(f"check_licenses: {problem}", file=sys.stderr)
    if problems:
        return 1
    print(f"check_licenses: ok, {NOTICES} covers every component")
    return 0


if __name__ == "__main__":
    sys.exit(main())
