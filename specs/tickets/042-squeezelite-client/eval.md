# 042: Squeezelite / Lyrion Music Server client: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Protocol parser (covers FR-1, FR-2)
- **Type**: automated
- **Steps**:
  1. Host tests with recorded server messages (hello, stream start, stop, volume, a PCM chunk)
- **Expected**: each message decoded to the expected state change.

### E-2: Connect and play (covers FR-1, FR-2, FR-3)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset; also `AKA_TEST_LMS`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 700 "wifi connect" "mode set netclient:lyrion"`
- **Expected**: `lyrion: connected server=` and after starting a track on the server `play`-equivalent log lines; `lyrion: stats underruns=` is 3 or less after 10 minutes.

### E-3: Gapless playlist (covers FR-3)
- **Type**: human
- **Steps**:
  1. Play an album whose tracks flow into each other from the server
- **Expected**: no silence or click at the track change.

### E-4: Server loss (covers FR-4)
- **Type**: human
- **Steps**:
  1. Stop the server during playback, then start it again
- **Expected**: `lyrion: server lost` and reconnection within 10 s.

### E-5: Resources (covers FR-5, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 80 "status" "mode set netclient:lyrion" "status" "mode set local" "status"`
- **Expected**: PSRAM drop at most 2097152 and internal at most 102400 while running; returned within 65536/8192 after leaving; CPU use shown by `status` tasks under 10 % when idle.

### E-6: Build flag (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. Build with `CONFIG_AKA_NET_LYRION=n` and compare `idf.py size`; `mode list`
- **Expected**: image smaller and the mode absent from the list.

## Edge case checks

### E-7: Unknown codec and no server (covers edge:codec)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "settings set lyrion_server ''" "mode set netclient:lyrion"`
- **Expected**: `ERR no server` naming the setting.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2 |
| FR-2 | E-1, E-2 |
| FR-3 | E-2, E-3 |
| FR-4 | E-4 |
| FR-5 | E-5, E-6 |
| NFR-1 | E-5 |
| edge:codec | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
