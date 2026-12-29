#!/usr/bin/env python3
"""Does ws_proof.py catch real changes, and pass white space changes?

    ws_selftest.py <path of ws_proof.py>
"""
import importlib.util
import subprocess
import sys
import tempfile
from pathlib import Path

PROOF = sys.argv[1]
BASE = '#define P dir/\n#include <a/b.h>\n#define M(x) ((x) + 1)\n/* c */ #define N 2\nint f(int a)\n{\n    // note\n    return a++ + M(a);\n}\nconst char *s = "x y";\n'

SAME = {
    "indent": BASE.replace("    return", "  return"),
    "splice added": BASE.replace("#define M(x) ((x) + 1)", "#define M(x)                       \\\n    ((x) + 1)"),
    "comment spacing": BASE.replace("// note", "//   note"),
    "lines joined": BASE.replace("int f(int a)\n{", "int f(int a) {"),
}
DIFFERENT = {
    "space inside a macro body": BASE.replace("dir/", "dir /"),
    "header name": BASE.replace("<a/b.h>", "<a / b.h>"),
    "++ split": BASE.replace("a++ +", "a+ + +"),
    "string": BASE.replace('"x y"', '"x  y"'),
    "function-like to object-like": BASE.replace("M(x) (", "M (x) ("),
    "directive swallows code": BASE.replace("((x) + 1)\n/* c */", "((x) + 1) /* c */"),
    "comment swallows code": BASE.replace("// note\n   ", "// note"),
    "directive after comment split": BASE.replace("#define N 2", "#define N\n2"),
    "token added": BASE.replace("return a++", "return (a)++"),
    "comment words changed": BASE.replace("// note", "// not"),
    "trailing space after splice": BASE.replace("#define M(x) ", "#define M(x) \\ \n"),
}


def run(new: str, name: str = "main/x.c") -> int:
    with tempfile.TemporaryDirectory() as temp:
        for tree, text in (("old", BASE), ("new", new)):
            path = Path(temp, tree, name)
            path.parent.mkdir(parents=True)
            path.write_text(text)
        return subprocess.run([sys.executable, PROOF, f"{temp}/old", f"{temp}/new"],
                              capture_output=True).returncode


failures = [f"reported as different: {what}" for what, text in SAME.items() if run(text) != 0]
failures += [f"MISSED: {what}" for what, text in DIFFERENT.items() if run(text) != 1]
failures += [] if run(BASE + "\n", "main/CMakeLists.txt") == 1 else ["MISSED: non-C file changed"]
spec = importlib.util.spec_from_file_location("ws_proof", PROOF)
proof = importlib.util.module_from_spec(spec)
spec.loader.exec_module(proof)
for label, function in (("own tokenizer", proof.tokens), ("clang", proof.clang_tokens)):
    for what, new in {**SAME, **DIFFERENT}.items():
        if what == "space inside a macro body":
            continue
        try:
            differs = function(new) != function(BASE) or proof.includes(new) != proof.includes(BASE)
        except ValueError:
            differs = True
        if differs != (what in DIFFERENT):
            failures.append(f"{label} alone judges wrongly: {what}")
for line in failures:
    print(line)
print(f"ws_selftest: {len(SAME)} white-space changes and {len(DIFFERENT) + 1} real changes, "
      f"{len(failures)} judged wrongly")
sys.exit(1 if failures else 0)
