"""Compare the objects of two builds with debug information removed.

    obj_compare.py <copy of the old build's esp-idf/{main,aka_*} objects> <new build folder>

Needs ESP-IDF loaded (export.sh).
"""
import subprocess
import sys
import tempfile
from pathlib import Path

OBJCOPY, OBJDUMP = "xtensa-esp32s3-elf-objcopy", "xtensa-esp32s3-elf-objdump"


def stripped(path: Path, temp: str, label: str) -> bytes:
    out = Path(temp, label)
    subprocess.run([OBJCOPY, "--strip-debug", str(path), str(out)], check=True)
    return out.read_bytes()


def dump(path: Path) -> "list[str]":
    text = ""
    for args in (["-d", "-r", "--no-show-raw-insn"], ["-s", "-j", ".rodata", "-j", ".data"]):
        run = subprocess.run([OBJDUMP, *args, str(path)], capture_output=True, text=True,
                             check=False)
        text += run.stdout
    return [line for line in text.splitlines() if "file format" not in line]


def main() -> int:
    old, new = Path(sys.argv[1]), Path(sys.argv[2])
    names = sorted(p.relative_to(old) for p in old.rglob("*.obj"))
    fresh = [path for pattern in ("esp-idf/main/**/*.obj", "esp-idf/aka_*/**/*.obj")
             for path in new.glob(pattern)]
    different = []
    with tempfile.TemporaryDirectory() as temp:
        for name in names:
            if stripped(old / name, temp, "a") != stripped(new / name, temp, "b"):
                different.append(name)
    print(f"objects: {len(names)} before, {len(fresh)} after, "
          f"{len(names) - len(different)} identical without debug information, "
          f"{len(different)} differ")
    for name in different:
        a, b = dump(old / name), dump(new / name)
        lines = [(x, y) for x, y in zip(a, b) if x != y]
        print(f"DIFFERS {name}: {len(a)} and {len(b)} dump lines, {len(lines)} unequal")
        for x, y in lines[:12]:
            print(f"    - {x.strip()}\n    + {y.strip()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
