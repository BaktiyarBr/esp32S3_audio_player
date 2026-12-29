# 046: iPhone media remote and notifications over BLE (AMS and ANCS): Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: AMS parser (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host tests with recorded Entity Update packets for track title, artist, duration and player state
- **Expected**: values decoded exactly.

### E-2: ANCS parser (covers FR-3)
- **Type**: automated
- **Steps**:
  1. Host tests with recorded notification source and data packets for an incoming call and a message
- **Expected**: category, app id, title and message extracted.

### E-3: Remote control (covers FR-2)
- **Type**: human
- **Steps**:
  1. Play music on the iPhone, press the player's play/pause, next and volume keys while the `PHONE` session is active
- **Expected**: the iPhone responds to each.

### E-4: Now playing (covers FR-1)
- **Type**: human
- **Steps**:
  1. Change tracks on the iPhone
- **Expected**: title and artist update on the player.

### E-5: Call toast (covers FR-3)
- **Type**: human
- **Steps**:
  1. Call the iPhone
- **Expected**: toast `ancs: call from <name>` shows for 5 s.

### E-6: Disable and memory (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "status" "ble on" "ble ams on" "status" "ble ams off" "status"`
- **Expected**: memory returns to within 4096 bytes after `ble ams off`.

## Edge case checks

### E-7: Nothing playing (covers edge:idle)
- **Type**: human
- **Steps**:
  1. Stop music on the phone
- **Expected**: `Phone idle` shown.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-4 |
| FR-2 | E-3 |
| FR-3 | E-2, E-5 |
| FR-4 | E-6 |
| edge:idle | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
