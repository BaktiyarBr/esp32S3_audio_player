# 022: UI framework and widgets: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Demo screen golden (covers FR-1, FR-2, FR-3, FR-7)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 16 "ui show demo" "lcd dump"`
  2. compare with `tests/golden/ui_demo_main.txt`
- **Expected**: the dump equals the golden file (header inverted, icons present).

### E-2: List navigation (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "ui show demo" "ui key enc rot +1" "ui key enc rot +1" "lcd dump"`
- **Expected**: the third row is inverted and the scrollbar thumb moved; compare with `ui_demo_sel2.txt`.

### E-3: Marquee (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host test with fake clock: 30-character string in a 14-character box
- **Expected**: offset stays 0 for 1 s, then advances 1 px per 100 ms, pauses 1 s at the end, restarts.

### E-4: Toast and popup (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "ui toast Hello" "lcd dump"`
- **Expected**: dump shows `Hello`; 2.5 s later a second dump no longer shows it.

### E-5: Icons (covers FR-3)
- **Type**: automated
- **Steps**:
  1. Host test renders each of the 13 icons and compares with `tests/golden/icons.txt`
- **Expected**: all 13 match.

### E-6: Redraw cost (covers FR-6, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "tone 1000 44100 16 12 both" "ui show demo" "ui key enc rot +1" "ui key enc rot +1"`
- **Expected**: no `ui: slow draw`; `audio: tone done` with `underruns=0`.

### E-7: Look (covers FR-2)
- **Type**: human
- **Steps**:
  1. Open `ui show demo` and move through it
- **Expected**: readable, consistent with the mockups in `docs/features.md` section 12.

### E-9: Menu and status registration (covers FR-8, FR-9)
- **Type**: automated
- **Steps**:
  1. Host test registers two menu items with orders 20 and 10 and sets the Wi-Fi icon on, then off
- **Expected**: the menu lists order 10 before 20; the icon pixels appear and disappear.

## Edge case checks

### E-8: Empty list (covers edge:empty)
- **Type**: automated
- **Steps**:
  1. Host test: list with 0 items, key events
- **Expected**: no crash, events ignored.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-1, E-7 |
| FR-3 | E-1, E-5 |
| FR-4 | E-2 |
| FR-5 | E-3 |
| FR-6 | E-4, E-6 |
| FR-7 | E-1 |
| FR-8 | E-9 |
| FR-9 | E-9 |
| NFR-1 | E-6 |
| edge:empty | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-9 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
