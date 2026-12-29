# 024: Library browse, queue and favourites screens: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Albums list golden (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "lib scan" "ui show albums" "lcd dump"`
  2. compare with `tests/golden/albums.txt` built from the 500-track library
- **Expected**: header `ALBUMS` plus counter, first row inverted with the first album name.

### E-2: Play from list (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "ui show tracks" "ui key enc push" "queue list"`
- **Expected**: `play: start` appears and `queue list` holds the rest of the list.

### E-3: Context menu (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "ui show tracks" "ui key enc long" "lcd dump"`
- **Expected**: dump shows `Play next`, `Add to queue`, `Add to playlist`, `Favourite` (and `Play album` after scrolling).

### E-4: Queue screen (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "queue add /sdcard/test.flac" "ui show queue" "lcd dump"`
- **Expected**: row 2 starts with `>` and the file title.

### E-5: Favourites file (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "fav add /sdcard/test.flac" "fav list"`
- **Expected**: `fav: /sdcard/test.flac` printed; the file `/sdcard/.aka/fav.txt` contains that line (`cat /sdcard/.aka/fav.txt`).

### E-6: Search entry (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host test: key sequence rotate +1 push (a), rotate to OK push
- **Expected**: query string `a` is submitted exactly once.

### E-8: Playlist editing (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "pl create ticket24" "pl add ticket24 /sdcard/test.flac" "pl add ticket24 /sdcard/test/flac_44100_16.flac" "pl remove ticket24 0" "cat /sdcard/Playlists/ticket24.m3u8" "pl rename ticket24 t24b" "pl list" "pl delete t24b" "pl list"`
- **Expected**: `cat` shows only `../test/flac_44100_16.flac`; the first `pl list` has `t24b`, the second does not.

## Edge case checks

### E-7: Empty library (covers edge:empty)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "lib clear" "ui show albums" "lcd dump"`
- **Expected**: dump contains `No music`.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2, E-3 |
| FR-3 | E-4 |
| FR-4 | E-5 |
| FR-5 | E-6 |
| FR-6 | E-8 |
| edge:empty | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
