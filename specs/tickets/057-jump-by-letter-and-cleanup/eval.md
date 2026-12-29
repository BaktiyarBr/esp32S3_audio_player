# 057: Jump by letter, and removal of the old text look: Evaluation

## Setup
All commands run from the project root.
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` exists).
3. Reference pictures come from the mock-up: `node design/lcd/render.js <tape|type> <screen> [row] [state JSON]` prints 48 rows of 84 characters, `#` dark and `.` clear, the format of `lcd dump`.
4. Board checks need the board on `/dev/ttyUSB0` and the ticket 002 fixture pack on its card. Run every board command through `firmware/aka_walkman/tools/hwlog.sh` (it takes the board lock). Exit 3 (`NO_BOARD`) means BLOCKED, not FAIL.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0, without compiler warnings in `main/` or `components/`, and the image fits the 6 MB app partition
- Host tests exit 0, with the new tests of this ticket: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build -j4 && ctest --test-dir $TMPDIR/host-build -j4 --output-on-failure`
- `firmware/aka_walkman/tools/format_check.sh` exits 0
- Host tests compare pictures with a small helper: at most 40 of the 4032 pixels may differ from the mock-up, unless a check says otherwise. A moved line or a wrong letter shows up; rounding does not.

## Acceptance checks

### E-1: Letter mode (covers FR-1, FR-2)
- **Type**: automated
- **Steps**:
  1. Host test with 200 artists: 3 fast steps; 4 fast steps and 2 more, then 600 ms; the same ended with a push; `Ólafur` and `10cc`
- **Expected**: 3 rows on; then the first entry of a letter two further, chosen and not opened; `O` and `#`.

### E-2: Speed (covers NFR-1)
- **Type**: automated
- **Steps**:
  1. Host test: 5,000 tracks on the fake card, one letter step, count reads
- **Expected**: At most 20 reads of the index; on the board, if a large library is on the card, at most 100 ms.

### E-3: Removed (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `git grep -nE "aka_ui_header|aka_ui_status_bar|aka_list_draw" -- firmware/aka_walkman`
- **Expected**: No line.

### E-4: Docs (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `grep -nE "14 columns|text only" docs/features.md`; `grep -n aka_look_rows docs/api.md`
- **Expected**: No line; at least one line.

### E-5: Feel (covers FR-1)
- **Type**: human
- **Steps**:
  1. Spin through a long list
- **Expected**: It starts when wanted and not by accident.

## Edge case checks

### E-6: No letter mode, ends (covers edge:lists, edge:ends)
- **Type**: automated
- **Steps**:
  1. Host test: queue, a list of 8, next at the last letter
- **Expected**: Row by row; row by row; stays.

## Regression checks
- Host tests of the untouched components still pass (same command)
- `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line
- `firmware/aka_walkman/tools/hwlog.sh 40 "play /sdcard/test.flac" "@wait 30" "session"`: the log shows `play: start` and `underruns=0`

## Traceability
| Requirement | Evals |
|---|---|
| FR-1 | E-1, E-5 |
| FR-2 | E-1 |
| FR-3 | E-3 |
| FR-4 | E-4 |
| NFR-1 | E-2 |
| edge:lists | E-6 |
| edge:ends | E-6 |

## Definition of done
- [ ] All automated checks pass
- [ ] All checks E-1…E-6 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
