# 003: SD card driver and FAT/exFAT mount: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Mount log (covers FR-1, FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12`
  2. check output
- **Expected**: log has `sd: mounted fs=` followed by `FAT` or `exFAT`, `size_mb=` greater than 0, `bus=4bit` or `bus=1bit`, `khz=` of 10000, 20000 or 40000.

### E-2: No card (covers FR-3)
- **Type**: human
- **Steps**:
  1. Remove the SD card, power-cycle, read the log
- **Expected**: `sd: no card` appears once, then `aka_walkman: boot ok`.

### E-3: Bench (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. Build with `CONFIG_AKA_SD_BENCH_AT_BOOT=y` (set in `sdkconfig`), flash
  2. `firmware/aka_walkman/tools/hwlog.sh -f 15`
- **Expected**: log has `sd: read_kBps=<n>` where n is at least 4000 (4-bit) or at least 1000 (1-bit).

### E-4: Path helper (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host tests `aka_sd_join`: `a/b`, `a/../b`, 300-char path, empty path
- **Expected**: `a/b` accepted; `a/../b`, the 300-char path and the empty path rejected with an error code.

### E-5: Events and retry logic (covers FR-3, FR-6)
- **Type**: automated
- **Steps**:
  1. Host test with a fake block device that fails 2 times then succeeds, and one that fails 4 times
- **Expected**: first case succeeds after 2 retries; second posts the error event after 3 retries.

### E-6: Mount time (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12`
  2. subtract timestamp of `core: module aka_sd init` from `sd: mounted`
- **Expected**: difference below 2000 ms.

### E-8: exFAT and shutdown (covers FR-2, FR-7)
- **Type**: automated
- **Steps**:
  1. Host test: build `components/fatfs` with a RAM disk, format it as exFAT, write and read a file with a UTF-8 name
  2. `diff -r ~/lib/esp-idf/components/fatfs firmware/aka_walkman/components/fatfs | grep -c "^[<>]"`
  3. Host test: run the shutdown registry with a mounted fake card
- **Expected**: the file reads back identical; the diff count is 2 (one changed line); the shutdown handler unmounts the card once.

## Edge case checks

### E-7: Unsupported fs and removal (covers edge:fs)
- **Type**: human
- **Steps**:
  1. Insert an NTFS card; separately pull the card during bench
- **Expected**: NTFS: `sd: unsupported fs`; pulled card: `sd: ... removed` event logged and the board keeps running.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-1, E-8 |
| FR-3 | E-2, E-5 |
| FR-4 | E-4 |
| FR-5 | E-3 |
| FR-6 | E-5 |
| FR-7 | E-8 |
| NFR-1 | E-6 |
| edge:fs | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
