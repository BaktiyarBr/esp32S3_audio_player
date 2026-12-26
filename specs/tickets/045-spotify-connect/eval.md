# 045: Spotify Connect receiver (optional): Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Flag off (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `idf.py build` with defaults; `grep -c SPOTIFY firmware/aka_walkman/sdkconfig`
- **Expected**: `CONFIG_AKA_SPOTIFY` is not set and the image has no cspot code (size smaller than with `=y`).

### E-2: Advertising (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset
  2. build with `CONFIG_AKA_SPOTIFY=y`
  3. `firmware/aka_walkman/tools/hwlog.sh -f 60 "wifi connect" "mode set netclient:spotify"`
  4. `avahi-browse -rt _spotify-connect._tcp | grep -i aka`
- **Expected**: the device is listed.

### E-3: Play from the app (covers FR-1, FR-2, NFR-1)
- **Type**: human
- **Steps**:
  1. Select the player in the Spotify app on a Premium account and play for 10 minutes
- **Expected**: audio plays; volume, skip, seek work; metadata and cover shown; underruns 3 or less.

### E-4: Memory (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 90 "status" "mode set netclient:spotify" "status"`
- **Expected**: PSRAM drop at most 3145728 and internal at most 153600.

### E-5: Credentials safety (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test: log filter with a credentials blob; `grep -r 'password\|token' docs/spotify.md`
- **Expected**: blob shown as `***`; doc contains no secrets.

### E-6: Docs (covers FR-4)
- **Type**: automated
- **Steps**:
  1. `grep -c -i -E 'premium|unofficial' docs/spotify.md`
- **Expected**: at least 2.

## Edge case checks

### E-7: Free account (covers edge:free)
- **Type**: human
- **Steps**:
  1. Try a free account
- **Expected**: `spotify: premium required` shown.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-2, E-3, E-5 |
| FR-2 | E-3 |
| FR-3 | E-1, E-4 |
| FR-4 | E-6 |
| NFR-1 | E-3 |
| edge:free | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
