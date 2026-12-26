# 031: USB OTG wiring feasibility report: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Report exists with sections (covers FR-1, FR-3)
- **Type**: automated
- **Steps**:
  1. `grep -c -E 'IO19|GPIO19|IO20|GPIO20' docs/usb-feasibility.md`
  2. `grep -c -E 'CP2102|VBUS' docs/usb-feasibility.md`
  3. `grep -c -E '\.kicad_sch|aka_walkman\.net' docs/usb-feasibility.md`
- **Expected**: all three counts are at least 1.

### E-2: Verdicts (covers FR-2)
- **Type**: automated
- **Steps**:
  1. `grep -E -i 'device audio|mass storage|host' docs/usb-feasibility.md | grep -c -E 'possible with a rework|not possible|possible'`
- **Expected**: at least 3 lines with a verdict.

### E-3: No design edits (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `git diff --stat HEAD -- '*.kicad_*' production | tail -1`
- **Expected**: no output.

### E-4: Evidence check (covers FR-1)
- **Type**: human
- **Steps**:
  1. Compare two claims in the report with the schematic in KiCad
- **Expected**: both claims match the schematic.

## Edge case checks

(Edge cases are covered by the acceptance checks above.)

## Regression checks
- Host tests still pass (same command as above)

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-4 |
| FR-2 | E-2 |
| FR-3 | E-1 |
| FR-4 | E-3 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-4 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
