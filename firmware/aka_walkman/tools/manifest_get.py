#!/usr/bin/env python3
"""Print one field of one entry of a fixture manifest.

  manifest_get.py <manifest.json> <relative file> <field>
  manifest_get.py <manifest.json> - <top-level field>

Lists are printed space separated, objects as JSON.
"""
import json
import sys
from pathlib import Path


def format_value(value: object) -> str:
    if isinstance(value, str):
        return value
    if isinstance(value, list):
        return " ".join(format_value(item) for item in value)
    return json.dumps(value, ensure_ascii=False, sort_keys=True)


def lookup(manifest: dict, name: str, field: str) -> object:
    if name == "-":
        record, where = manifest, "the manifest"
    else:
        record = next((e for e in manifest["files"] if e["name"] == name), None)
        where = name
        if record is None:
            raise LookupError(f"no file '{name}' in the manifest")
    if field not in record:
        raise LookupError(f"no field '{field}' in {where}")
    return record[field]


def main(argv: "list[str]") -> int:
    if len(argv) != 3:
        print("usage: manifest_get.py <manifest.json> <file|-> <field>", file=sys.stderr)
        return 2
    path, name, field = argv
    try:
        value = lookup(json.loads(Path(path).read_bytes()), name, field)
    except (OSError, ValueError, KeyError, TypeError, LookupError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(format_value(value))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
