#!/usr/bin/env python3
"""Prove that two versions of the firmware sources differ in white space only.

    ws_proof.py <old tree> <new tree>

Both trees hold main/ and components/. Every file is compared byte for byte; a
file that differs must be a C source or header, and must pass two independent
comparisons of its tokens:

1. a tokenizer of its own: names, numbers, punctuators, string and character
   literals and header names byte for byte, comments with white space removed,
   and the end of every preprocessor directive, so that code cannot move into or
   out of a directive or a comment unnoticed. Function-like macro definitions
   are told from object-like ones.
2. clang's raw lexer (clang -cc1 -dump-raw-tokens), compared the same way.

It also requires that the #include lines are the same, in the same order, and
that no macro gained or lost a space between two tokens of its definition: a
macro can be turned into text, as in TinyUSB's include path "freertos/".

What it cannot see: a macro that turns an argument into a string (#x, as in
assert) keeps the spacing of the argument where the macro is used. Comparing the
compiled objects covers that.
"""
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

C_SUFFIXES = (".c", ".h")
END = "<end of directive>"

TOKEN = re.compile(r'''
      (?P<line_comment>//[^\n]*)
    | (?P<block_comment>/\*.*?\*/)
    | (?P<header>(?<=include)[^\S\n]*<[^>\n]*>)
    | (?P<string>(?:u8|[uUL])?"(?:\\.|[^"\\\n])*")
    | (?P<char>[uUL]?'(?:\\.|[^'\\\n])*')
    | (?P<number>\.?\d(?:[eEpP][+-]|[A-Za-z0-9_.'])*)
    | (?P<name>[A-Za-z_]\w*)
    | (?P<punct>\.\.\.|<<=|>>=|->|\+\+|--|<<|>>|<=|>=|==|!=|&&|\|\||[-+*/%&|^]=|\#\#|[^\s])
    | (?P<newline>\n)
    | (?P<space>[^\S\n]+)
''', re.VERBOSE | re.DOTALL)

# kind 'spelling' [flags] Loc=<file:line:column> [flags]; versions of clang differ
# in which side of the location the flags are on. The spelling is C-escaped, and a
# long one has no space after its closing quote.
CLANG_TOKEN = re.compile(r"([a-z_0-9]+) +'(.*?)'[ \t]*((?:\[[^\n]*?\][ \t]*)*)"
                         r"Loc=<[^\n>]*>([^\n]*)\n", re.DOTALL)


def joined_lines(text: str) -> str:
    """The text with its line splices removed."""
    if re.search(r"\\[^\S\n]+\n", text):
        raise ValueError("a backslash is followed by white space at the end of a line")
    return re.sub(r"\\\r?\n", "", text)


def tokens(text: str) -> "list[str]":
    out, line_start, directive = [], True, False
    matches = list(TOKEN.finditer(joined_lines(text)))
    for index, match in enumerate(matches):
        kind, value = match.lastgroup, match.group()
        if kind == "newline":
            if directive:
                out.append(END)
            line_start, directive = True, False
            continue
        if kind == "space":
            continue
        if kind in ("line_comment", "block_comment"):
            out.append("".join(value.split()))
            continue
        if line_start and value == "#":
            directive = True
        line_start = False
        out.append(value.lstrip() if kind == "header" else value)
        if (directive and kind == "name" and len(out) >= 3 and out[-2] == "define"
                and out[-3] == "#" and index + 1 < len(matches)
                and matches[index + 1].group() == "("):
            out.append("<function-like>")
    if directive:
        out.append(END)
    return out


def clang_dump(text: str) -> "list[tuple[str, str, str]]":
    """(kind, spelling, flags) of every raw token. All of the dump must be read."""
    with tempfile.NamedTemporaryFile("wb", suffix=".c") as source:
        source.write(joined_lines(text).encode("utf-8", "surrogateescape"))
        source.flush()
        run = subprocess.run(["clang", "-cc1", "-dump-raw-tokens", "-x", "c", source.name],
                             capture_output=True, check=True)
    dump = run.stderr.decode("latin-1")
    found, position = [], 0
    while position < len(dump):
        match = CLANG_TOKEN.match(dump, position)
        if not match:
            raise ValueError(f"clang's dump was not understood at: {dump[position:position + 80]!r}")
        kind, escaped, flags_before, flags_after = match.groups()
        spelling = escaped.encode("latin-1").decode("unicode_escape").encode("latin-1")
        found.append((kind, spelling.decode("utf-8", "surrogateescape"),
                      flags_before + flags_after))
        position = match.end()
    return found


def clang_tokens(text: str) -> "list[str]":
    out, directive, spaced, previous, line_start = [], False, True, "", True
    for kind, value, _ in clang_dump(text):
        if kind == "eof":
            break
        if kind == "unknown" and not value.strip():
            if "\n" in value:
                if directive:
                    out.append(END)
                directive, line_start = False, True
            spaced = True
            continue
        if kind == "comment":
            out.append("".join(value.split()))
            spaced = True
            continue
        if kind == "hash" and line_start:
            directive = True
        line_start = False
        if directive and value == "(" and not spaced and previous == "define-name":
            out.append("<function-like>")
        out.append(value)
        previous = "define-name" if previous == "define" else value
        spaced = False
    if directive:
        out.append(END)
    return out


def includes(text: str) -> "list[str]":
    return [re.sub(r"^\s*#\s*include\s*", "", line).rstrip()
            for line in text.splitlines() if re.match(r"\s*#\s*include\b", line)]


def macro_spacing(text: str) -> "list[list[bool]]":
    """For every #define: whether white space comes before each of its tokens."""
    out = []
    for line in joined_lines(text).splitlines():
        match = re.match(r"\s*#\s*define\s+\w+(.*)$", line)
        if not match:
            continue
        spaced, gaps = False, []
        for token in TOKEN.finditer(match.group(1)):
            if token.lastgroup in ("space", "line_comment", "block_comment"):
                spaced = True
                continue
            # The space between the name and the replacement is not part of it.
            gaps.append(spaced and bool(gaps))
            spaced = False
        out.append(gaps)
    return out


def files(tree: Path) -> "set[str]":
    return {path.relative_to(tree).as_posix() for path in tree.rglob("*") if path.is_file()}


def compare(old: Path, new: Path, name: str) -> "tuple[int, int, list[str]]":
    """Tokens counted by each tokenizer and what differs, for one changed file."""
    before = (old / name).read_bytes().decode("utf-8", "surrogateescape")
    after = (new / name).read_bytes().decode("utf-8", "surrogateescape")
    try:
        own = tokens(before), tokens(after)
        clang = clang_tokens(before), clang_tokens(after)
    except (ValueError, subprocess.CalledProcessError) as error:
        return 0, 0, [f"{name}: {error}"]
    bad = []
    for text in (before, after):
        spelled = "".join("".join(value.split()) for _, value, _ in clang_dump(text))
        if spelled != "".join(joined_lines(text).split()):
            bad.append(f"{name}: clang's tokens do not add up to the file")
    if own[0] != own[1]:
        bad.append(f"{name}: tokens differ")
    if clang[0] != clang[1]:
        bad.append(f"{name}: clang's tokens differ")
    if includes(before) != includes(after):
        bad.append(f"{name}: #include lines differ")
    if macro_spacing(before) != macro_spacing(after):
        bad.append(f"{name}: spacing inside a macro definition differs")
    return len(own[0]), len(clang[0]), bad


def main() -> int:
    old, new = Path(sys.argv[1]), Path(sys.argv[2])
    old_files, new_files = files(old), files(new)
    bad = [f"{name}: only in one tree" for name in sorted(old_files ^ new_files)]
    changed = [name for name in sorted(old_files & new_files)
               if (old / name).read_bytes() != (new / name).read_bytes()]
    bad += [f"{name}: changed, but is not C" for name in changed
            if not name.endswith(C_SUFFIXES)]
    with ThreadPoolExecutor(max_workers=8) as pool:
        results = list(pool.map(lambda name: compare(old, new, name),
                                [name for name in changed if name.endswith(C_SUFFIXES)]))
    bad += [line for result in results for line in result[2]]
    for line in bad:
        print(f"ws_proof: DIFFERENT: {line}")
    print(f"ws_proof: {len(old_files)} files compared, {len(changed)} changed, "
          f"{sum(r[0] for r in results)} tokens (own tokenizer), "
          f"{sum(r[1] for r in results)} tokens (clang), {len(bad)} differences "
          "beyond white space")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
