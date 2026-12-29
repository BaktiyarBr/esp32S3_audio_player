# 044: MPD client mode: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Protocol tests against the fake server (covers FR-1, FR-4)
- **Type**: automated
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/fake_mpd.py --test` (starts the fake server and runs the host parser tests)
- **Expected**: list, find, queue, status, ACK error and quoting cases pass.

### E-2: Connect and browse (covers FR-1, FR-3, NFR-1)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset
  2. `python3 firmware/aka_walkman/tools/fake_mpd.py &`
  3. `firmware/aka_walkman/tools/hwlog.sh -f 60 "wifi connect" "mode set netclient:mpd" "mpd artists" "mpd status"`
- **Expected**: `mpd: artists=<n>` lines within 1 s; `mpd: state=` shown.

### E-3: Play the stream (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. fake MPD offers `/mpd.mp3` from the fixture MP3
  2. `firmware/aka_walkman/tools/hwlog.sh -f 60 "mpd play"`
- **Expected**: `radio:`/stream start log and decoded audio; `mpd pause` stops it.

### E-4: Real server (covers FR-2, FR-3)
- **Type**: human
- **Steps**:
  1. Use a real MPD with a streaming output
- **Expected**: browse, play, skip from the player work.

### E-5: Escaping (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test: artist `Guns N' "Roses"`
- **Expected**: command quoted correctly.

## Edge case checks

### E-6: Lost connection (covers edge:lost)
- **Type**: CLI
- **Steps**:
  1. stop the fake server for 20 s
- **Expected**: `mpd: reconnect` lines every 10 s, then `mpd: connected`.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2 |
| FR-2 | E-3, E-4 |
| FR-3 | E-2, E-4 |
| FR-4 | E-1, E-5 |
| NFR-1 | E-2 |
| edge:lost | E-6 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-6 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
