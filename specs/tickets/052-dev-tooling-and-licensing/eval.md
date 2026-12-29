# 052: Developer tooling, CI file and GPL compliance: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Format check (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `bash firmware/aka_walkman/tools/format_check.sh; echo rc=$?`
  2. add a badly formatted temporary file under `main/` and run it again
- **Expected**: `rc=0` clean; `rc=1` naming the bad file.

### E-2: CI file matches local commands (covers FR-2)
- **Type**: automated
- **Steps**:
  1. `python3 -c "import yaml;d=yaml.safe_load(open('.github/workflows/firmware.yml'));print(list(d['jobs']))"`
  2. `grep -c -E 'espressif/idf:v6.1|ctest|idf.py build' .github/workflows/firmware.yml`
- **Expected**: parses; at least 3 matches.

### E-3: Pinned dependencies and build doc (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `git ls-files firmware/aka_walkman/dependencies.lock`
  2. `grep -c -E 'export.sh|idf.py build|ctest' docs/building.md`
- **Expected**: lock file tracked; at least 3 matches.

### E-4: Licence check (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/check_licenses.py; echo rc=$?`
  2. add a temporary component directory `components/aka_tmp` and rerun
- **Expected**: `rc=0`; `rc=1` naming `aka_tmp`.

### E-5: Licensing doc (covers FR-5)
- **Type**: automated
- **Steps**:
  1. `grep -c -i -E 'GPL-3.0|esp_audio_codec|CC BY-NC-SA' docs/licensing.md`
- **Expected**: at least 3.

### E-6: Docs index and web flash (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `for f in docs/*.md; do grep -q "$(basename $f)" docs/index.md || echo MISSING $f; done`
  2. `python3 -c "import json;json.load(open('web-flash/manifest.json'))"`
- **Expected**: no MISSING lines; manifest is valid JSON.

## Edge case checks

### E-7: CRLF file (covers edge:crlf)
- **Type**: CLI
- **Steps**:
  1. run the format check on a file with CRLF line endings
- **Expected**: reported as not formatted.

## Regression checks
- Host tests still pass (same command as above)

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2 |
| FR-3 | E-3 |
| FR-4 | E-4 |
| FR-5 | E-5 |
| FR-6 | E-6 |
| edge:crlf | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
