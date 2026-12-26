# 038: AirPlay receiver (iPhone audio sink over Wi-Fi): Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Builds with upstream (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `cd firmware/aka_walkman && idf.py build`
  2. `grep -E 'AirPlay|airplay-esp32' docs/airplay.md | head -3`
  3. `head -1 LICENSE`
- **Expected**: build exits 0; docs name the pinned commit and licence; LICENSE is the GPL v3 text.

### E-2: Advertises over mDNS (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset
  2. `firmware/aka_walkman/tools/hwlog.sh -f 60 "wifi connect" "mode set airplay"`
  3. on the same network: `avahi-browse -rt _airplay._tcp | grep aka_walkman`
- **Expected**: the service `aka_walkman` is listed with an IP.

### E-3: Play from an iPhone (covers FR-2, FR-3, FR-5, NFR-1)
- **Type**: human
- **Steps**:
  1. On an iPhone choose `aka_walkman` in Control Center and play music from Apple Music or YouTube for 10 minutes
- **Expected**: audio plays through the headphones within 3 s; `airplay: stats underruns=` is 3 or less; no crashes.

### E-4: Stream from a computer (covers FR-3, FR-6)
- **Type**: CLI
- **Steps**:
  1. `pip install pyatv` in a temporary venv; `atvremote --address <ip> stream_file=$TMPDIR/sd/test.flac` (or a RAOP sender such as `owntone`)
  2. `firmware/aka_walkman/tools/hwlog.sh 30 "status"`
- **Expected**: `play`/`airplay: stream start` lines appear, audio is played (underruns 3 or less in the stats line); BLOCKED if pyatv cannot stream to this receiver (then rely on the iPhone check).

### E-5: Metadata and volume (covers FR-4)
- **Type**: human
- **Steps**:
  1. Play a track with cover art; move the iPhone volume slider; press the player's next key
- **Expected**: title, artist and cover show on the display; loudness follows the slider; the iPhone skips to the next track.

### E-6: Memory and cleanup (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 90 "status" "mode set airplay" "status" "mode set local" "status"`
- **Expected**: while running internal heap is at most 153600 bytes and PSRAM at most 4194304 bytes lower than the first reading; after leaving both are within 8192 and 65536 bytes of it.

### E-7: Resampler option (covers FR-3)
- **Type**: automated
- **Steps**:
  1. Host test of the 44.1→48 kHz path with a 1 kHz sine
- **Expected**: output rate 48000, tone still at 1 kHz ±0.5 %, THD+N below -80 dB.

### E-9: No closed codec (covers FR-1, FR-3)
- **Type**: CLI
- **Steps**:
  1. `grep -rl esp_audio_codec firmware/aka_walkman/components firmware/aka_walkman/dependencies.lock firmware/aka_walkman/build/project_description.json | wc -l`
- **Expected**: prints 0.

## Edge case checks

### E-8: Wi-Fi loss and second sender (covers edge:net)
- **Type**: human
- **Steps**:
  1. Switch off the access point for 20 s during playback; start a second sender
- **Expected**: `airplay: network lost` then resumes; second sender takes over cleanly.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-9 |
| FR-2 | E-2, E-3 |
| FR-3 | E-3, E-4, E-7, E-9 |
| FR-4 | E-5 |
| FR-5 | E-3, E-6 |
| FR-6 | E-4 |
| NFR-1 | E-3 |
| edge:net | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-9 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
