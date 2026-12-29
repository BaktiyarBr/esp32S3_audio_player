# 041: Internet radio and HTTP stream player: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Play ICY stream (covers FR-1, FR-3)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset
  2. `python3 firmware/aka_walkman/tools/icy_server.py --file $TMPDIR/sd/test/mp3_44100.mp3 --port 8000 --loop &`
  3. `firmware/aka_walkman/tools/hwlog.sh -f 60 "wifi connect" "radio add test http://<host-ip>:8000/stream" "radio play 0"`
- **Expected**: `radio: title=` shows the title the server sends within 4 s of play and audio frames are decoded (`underruns=0` after 30 s).

### E-2: Station list (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "radio list" "ui show stations" "lcd dump"`
- **Expected**: `radio list` prints the saved station; dump has its name.

### E-3: Reconnect (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. restart the test server (kill and start) while playing
  2. `firmware/aka_walkman/tools/hwlog.sh 60`
- **Expected**: `radio: reconnect n=1` or higher then audio resumes.

### E-4: TLS error (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. Create a self-signed certificate: `openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=test -keyout $TMPDIR/k.pem -out $TMPDIR/c.pem`
  2. Serve it: `python3 firmware/aka_walkman/tools/icy_server.py --file $TMPDIR/sd/test/mp3_44100.mp3 --port 8443 --cert $TMPDIR/c.pem --key $TMPDIR/k.pem &`
  3. `firmware/aka_walkman/tools/hwlog.sh -f 60 "wifi connect" "@wait 10" "radio add tls https://<host-ip>:8443/stream" "radio list" "radio play 1"` (`<host-ip>` from `ip route get 1.1.1.1`)
- **Expected**: `radio: tls error`, board keeps running.

### E-5: Real station (covers FR-1, FR-5)
- **Type**: human
- **Steps**:
  1. Play a public HTTPS MP3 or AAC radio station for 5 minutes
- **Expected**: audio continuous; titles shown.

### E-6: Parser tests (covers FR-1, FR-2)
- **Type**: automated
- **Steps**:
  1. Host tests: ICY metadata block parser with metaint 16000 and a 3-block stream; M3U with `#EXTINF`
- **Expected**: titles extracted; entries parsed.

### E-7: Memory (covers NFR-1, NFR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "status" "radio play 0" "status"`
- **Expected**: PSRAM drop at most 3145728 and internal at most 102400; start within 4 s.

## Edge case checks

### E-8: Not audio (covers edge:notaudio)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "radio add x http://<host-ip>:8000/index.html" "radio play 2"`
- **Expected**: `radio: unsupported`.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-5, E-6 |
| FR-2 | E-2, E-6 |
| FR-3 | E-1 |
| FR-4 | E-3 |
| FR-5 | E-4, E-5 |
| NFR-1 | E-7 |
| NFR-2 | E-7 |
| edge:notaudio | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
