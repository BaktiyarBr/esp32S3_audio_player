# 018: Library index and search: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Scan 500 tracks (covers FR-1, FR-6)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --library 500 --out $TMPDIR/lib` then copy `$TMPDIR/lib/lib` to the card (the user's card or the worker's own); if the card cannot be written from here, this check is BLOCKED
  2. `firmware/aka_walkman/tools/hwlog.sh -f 60 "lib scan"`
- **Expected**: `lib: scan done tracks=500` with `scan_ms=` below 25000 (20 files/s).

### E-2: Rescan unchanged (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "lib scan" "lib scan"`
- **Expected**: second `scan_ms=` below 5000 and `tracks=500`.

### E-3: Load at boot (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12`
- **Expected**: `lib: loaded tracks=500` within 1000 ms of the module init line.

### E-4: Queries (covers FR-4, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "lib artists" "lib albums" "lib search artist 3" "lib genres"`
- **Expected**: each prints `lib: query=<name> results=<n> ms=<n>` with `ms` below 50; artists list is sorted case-insensitively.

### E-5: Sorting and search logic (covers FR-4, FR-5)
- **Type**: automated
- **Steps**:
  1. Host tests: sort `The Beatles`, `abba`, `Zed`; search `éa` folding; track order disc/track/title
- **Expected**: order is abba, The Beatles, Zed; `ea` finds `éa`; tracks in disc, track, title order.

### E-6: 20 000 track limits (covers NFR-1, NFR-2)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --library 20000 --out $TMPDIR/lib20k`, copy to the card, `lib scan`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 900 "lib scan" "status" "lib search a"`
- **Expected**: `lib: query=search` with `ms` below 50; `heap_psram_free` dropped by at most 4194304 bytes compared with the run without a library.

## Edge case checks

### E-7: Interrupted scan and no tags (covers edge:scan)
- **Type**: human
- **Steps**:
  1. Pull the card during a scan; add `x.mp3` without tags and rescan
- **Expected**: `lib: scan aborted` and no partial index file; the untagged file appears with title `x` and artist `Unknown`.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2 |
| FR-3 | E-3 |
| FR-4 | E-4, E-5 |
| FR-5 | E-4, E-5 |
| FR-6 | E-1 |
| NFR-1 | E-6 |
| NFR-2 | E-6 |
| edge:scan | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
