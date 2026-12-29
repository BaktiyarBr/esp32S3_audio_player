# 054: Screen looks: type, drawing kit, settings, menu: Evaluation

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

### E-1: Type (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test: `Teardrop`, `Группа крови`, `Jóga`, `日本` in bold, mini and stretched, against pictures made with the mock-up code
- **Expected**: Within the picture limit; two boxes for `日本`.

### E-2: Kit in both looks (covers FR-2, FR-3)
- **Type**: automated
- **Steps**:
  1. Host test for `library 2`, `settings 0`, `nocard`, `confirm`, `search 6`, `sleep`, `menu` and the toast `Locked`, for example against `node design/lcd/render.js tape library 2` and `node design/lcd/render.js type settings 0`
- **Expected**: Within the picture limit in both looks.

### E-3: Settings (covers FR-4, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 24 "settings set look 0" "ui show settings" "ui key enc push" "ui key enc rot +1" "ui key enc push" "@wait 3" "lcd dump"`
  2. `firmware/aka_walkman/tools/hwlog.sh 14 "settings get look" "settings set look 0"`
  3. Host test: `aka_ui_may_move()` for the three values with the backlight on and off
- **Expected**: The dump shows `LOUD TYPE`; `look` is still 1 after the restart; true/false, true/true, false/false.

### E-4: Menu, speed, lock (covers FR-3, FR-6, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh 30 "ui show menu" "ui key enc rot +4" "ui key enc push" "@wait 1" "ui back" "settings set look 1" "ui key enc rot +4" "settings set look 0"`
  2. Host test: lock and unlock, read `aka_ui_locked()`
- **Expected**: The chosen screen opens; no `ui: slow draw`, no crash; true, then false.

### E-5: Look (covers FR-2)
- **Type**: human
- **Steps**:
  1. Turn through menu and settings in both looks
- **Expected**: Readable at arm's length, no smearing.

### E-7: Byte-wise drawing (covers FR-7)
- **Type**: automated
- **Steps**:
  1. Host test with a fixed random seed: 2,000 filled, inverted and shaded boxes, discs and texts at positions from -20 to 100, with and without a clip area, on a framebuffer with random content; each is also drawn by a simple pixel-by-pixel version kept in the test
  2. The existing `aka_lcd` host tests and their golden pictures, unchanged
- **Expected**: Every framebuffer is identical, byte for byte; the existing tests pass.

### E-8: Compiler setting (covers NFR-2)
- **Type**: CLI
- **Steps**:
  1. After the build: `python3 -c "import json; c=[e for e in json.load(open('firmware/aka_walkman/build/compile_commands.json')) if '/components/aka_lcd/' in e['file'] or '/components/aka_ui/' in e['file']]; print(len(c), all([o for o in e['command'].split() if o.startswith('-O')][-1]=='-O2' for e in c))"`
  2. `git diff main -- firmware/aka_walkman/sdkconfig.defaults`
- **Expected**: A number above 0 and `True`; no `CONFIG_COMPILER_OPTIMIZATION` line in the diff.

## Edge case checks

### E-6: Odd input (covers edge:long, edge:empty, edge:range)
- **Type**: automated
- **Steps**:
  1. Host test: a 60-letter label with a value, 0 rows, `look` = 7 in the store
- **Expected**: The label scrolls and leaves the value alone; a notice; Cassette.

## Regression checks
- Host tests of the untouched components still pass (same command)
- `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line
- `firmware/aka_walkman/tools/hwlog.sh 40 "play /sdcard/test.flac" "@wait 30" "session"`: the log shows `play: start` and `underruns=0`

## Traceability
| Requirement | Evals |
|---|---|
| FR-1 | E-1 |
| FR-2 | E-2, E-5 |
| FR-3 | E-2, E-4 |
| FR-4 | E-3 |
| FR-5 | E-3 |
| FR-6 | E-4 |
| FR-7 | E-7 |
| NFR-1 | E-4 |
| NFR-2 | E-8 |
| edge:long | E-6 |
| edge:empty | E-6 |
| edge:range | E-6 |

## Definition of done
- [ ] All automated checks pass
- [ ] All checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
