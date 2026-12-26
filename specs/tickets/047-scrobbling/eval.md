# 047: Scrobbling to Last.fm and ListenBrainz: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Rule logic (covers FR-1, FR-4)
- **Type**: automated
- **Steps**:
  1. Host tests: 20 s track, 3 min track played 50 %, 10 min track played 4 min, seek forward, pause, replay
- **Expected**: only the correct ones are recorded; replay counts again.

### E-2: Offline queue (covers FR-1, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "settings set scrobble_test_fast 1" "play /sdcard/test.flac"`
- **Expected**: after the test shortcut shortens thresholds, `scrobble: queued` and the entry appears in `scrobble.queue` (read with `cat /sdcard/.aka/scrobble.queue`); time to record under 20 ms in the log.

### E-3: Submit to the fake server (covers FR-2, FR-3)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset
  2. `python3 firmware/aka_walkman/tools/fake_scrobble_server.py --port 8100 &`
  3. `firmware/aka_walkman/tools/hwlog.sh -f 70 "wifi connect" "scrobble flush"`
- **Expected**: `scrobble: submit n=1 service=lb ok=1`; the fake server prints the received listen; the queue file is empty afterwards; the log contains no token.

### E-4: Signature (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host test: Last.fm `api_sig` for a known parameter set
- **Expected**: matches the documented MD5 example.

### E-5: Failure back-off (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host test: server returns 500 three times then 200
- **Expected**: retries after 1, 5, 30 minutes (fake clock), then succeeds; entries stay until accepted.

### E-6: Queue limit (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host test: 5001 entries
- **Expected**: oldest dropped, `queue full` logged.

## Edge case checks

### E-7: No clock (covers edge:time)
- **Type**: automated
- **Steps**:
  1. Host test: entry created with an invalid system time then NTP sync
- **Expected**: entry stamped correctly after sync.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2 |
| FR-2 | E-3, E-4, E-5 |
| FR-3 | E-3 |
| FR-4 | E-1 |
| FR-5 | E-6 |
| NFR-1 | E-2 |
| edge:time | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
