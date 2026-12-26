# 015: Playback engine: queue, transport, playlists: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Play a file (covers FR-1, FR-2)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 50 "play /sdcard/test.flac"`
- **Expected**: log has `play: start file=/sdcard/test.flac rate=44100 bits=16` and, after 30 s, `play: pos_ms=` lines with `underruns=0`.

### E-2: Pause, resume, seek (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test.flac" "pause" "resume" "seek 5000" "stop"`
- **Expected**: each command ends in `OK`; `play: seek ms=5000` appears; after `stop` no further `play: pos_ms=` lines.

### E-3: Queue and end (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "queue clear" "queue add /sdcard/test/flac_44100_16.flac" "queue add /sdcard/test/wav_44100_16.wav" "queue list" "next"`
- **Expected**: `queue list` shows two entries; after `next` the second track starts; `play: queue end` appears about 10 s later.

### E-4: Shuffle and repeat (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test: shuffle a 10-entry queue with seed 7 twice; repeat modes with a 3-entry queue
- **Expected**: same seed gives the same order; every entry once per round; repeat one repeats the same entry; repeat all wraps.

### E-5: Playlists and CUE (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host tests parse `list.m3u8`, `list.pls`, `album.cue` from the fixture pack and a CUE with two FILE lines
- **Expected**: M3U/PLS give the listed entries in order; CUE gives 3 entries with the right start offsets (INDEX 01 frames converted to ms).

### E-6: Events and shutdown (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "play /sdcard/test.flac" "power off dry"`
- **Expected**: log shows `AKA_EVENT_PLAY_STARTED`-equivalent log line `play: event started`, then `play: event paused (shutdown)`, then `power: shutdown sequence done (dry)`.

### E-7: Long play and skip latency (covers NFR-1, NFR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 90 "play /sdcard/test/flac_192000_24.flac" "status" "next"`
- **Expected**: no `underruns=` above 0 for 60 s; the time from `next` to the next `play: start` is under 300 ms.

## Edge case checks

### E-8: Bad tracks (covers edge:bad)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "queue clear" "queue add /sdcard/test/corrupt_truncated.flac" "queue add /sdcard/test.flac" "next"`
- **Expected**: `play: error` for the corrupt file, then `play: start file=/sdcard/test.flac` follows; a missing playlist entry is logged and skipped.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-1, E-2 |
| FR-3 | E-3 |
| FR-4 | E-4 |
| FR-5 | E-5 |
| FR-6 | E-6 |
| NFR-1 | E-7 |
| NFR-2 | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
