# 036: Wi-Fi manager, setup portal, mDNS and time: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Connect with saved network (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset
  2. `export` the two variables then:
  3. `firmware/aka_walkman/tools/hwlog.sh -f 40 "wifi add \"$AKA_TEST_SSID\" \"$AKA_TEST_PASS\"" "wifi connect" "wifi status" "time"`
- **Expected**: `wifi: state=up ssid=<the test ssid> ip=` and `time: ... synced=1`; the password never appears in the output.

### E-2: Failover (covers FR-1)
- **Type**: human
- **Steps**:
  1. Save two networks, switch off the first access point
- **Expected**: the player joins the second within 15 s.

### E-3: Setup portal (covers FR-2)
- **Type**: human
- **Steps**:
  1. With no saved networks `mode set setup`, join `aka_walkman-XXXX` with a phone using the password on the display
- **Expected**: portal opens automatically, lists networks, saving joins the network and the AP stops.

### E-4: mDNS (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. On the same network: `avahi-resolve -n walkman.local` or `ping -c1 walkman.local`
- **Expected**: resolves to the IP from `wifi status`.

### E-5: Credential handling (covers FR-1, NFR-1)
- **Type**: automated
- **Steps**:
  1. Host test: log filter given a line with a password; save 9 networks; password of 64 chars
- **Expected**: password replaced by `***`; the ninth replaces the network unused for longest; 64-char password rejected.

### E-6: Timing (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset
  2. `firmware/aka_walkman/tools/hwlog.sh -f 40 "wifi connect" "wifi status"`
- **Expected**: `wifi: state=up` within 8000 ms of `wifi: connecting`.

### E-8: Power save and settings (covers FR-4, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "wifi status" "ui show settings" "lcd dump"`
- **Expected**: `local` mode shows `state=off`; settings dump has a `Wi-Fi` row.

### E-9: Wi-Fi on request (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test with a fake driver in `local` mode: two `aka_wifi_acquire` calls with different reasons, then both releases; `wifi connect` then a mode change
- **Expected**: driver starts once, stops only after the second release, and stops on the mode change.

## Edge case checks

### E-7: Wrong password (covers edge:auth)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "wifi add \"$AKA_TEST_SSID\" wrongpass" "wifi connect"`
- **Expected**: `wifi: auth failed` then no crash.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2, E-5 |
| FR-2 | E-3 |
| FR-3 | E-4 |
| FR-4 | E-8, E-9 |
| FR-5 | E-8 |
| NFR-1 | E-5, E-6 |
| edge:auth | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-9 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
