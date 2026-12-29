# 037: Web UI, file upload, OTA over Wi-Fi and WebDAV share: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.
5. Checks E-2, E-3, E-5 and E-8 write, so set a password first on the console with `settings set web_password test1234` and add `-u user:test1234` to every write request (`--webdav-user`/`--webdav-pass` for rclone). E-7 clears it first with `settings set web_password ""`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Static pages (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset
  2. `curl -s -o /dev/null -w '%{http_code}' http://walkman.local/` and `/settings`, `/files`, `/update`
- **Expected**: each returns 200.

### E-2: API read and write (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `curl -s http://walkman.local/api/settings`
  2. `curl -s -X POST -d '{"volume":35}' http://walkman.local/api/settings`
  3. `curl -s http://walkman.local/api/settings | grep volume`
- **Expected**: JSON with the volume key; after the POST the value is 35 (with a password set, use `-u`).

### E-3: Upload (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `head -c 20000000 /dev/urandom > $TMPDIR/big.bin && time curl -s -T $TMPDIR/big.bin http://walkman.local/api/files/upload/big.bin`
  2. `curl -s http://walkman.local/api/files/list | grep big.bin`
- **Expected**: speed at least 800 kB/s (20 MB in at most 25 s); the file is listed with the right size.

### E-4: Path safety (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `curl --path-as-is -s -o /dev/null -w '%{http_code}' -T $TMPDIR/big.bin 'http://walkman.local/api/files/upload/../evil.bin'`
- **Expected**: 400 (or 403), no file outside the card path.

### E-5: WebDAV (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `rclone lsd :webdav:/ --webdav-url http://walkman.local/dav/` (or `cadaver`)
  2. `rclone copy $TMPDIR/big.bin :webdav:/ --webdav-url http://walkman.local/dav/`
- **Expected**: lists the card's folders and copies the file.

### E-6: iPhone Files app (covers FR-3)
- **Type**: human
- **Steps**:
  1. Files > Connect to Server > `http://walkman.local/dav/`
- **Expected**: folders open; a song copies in.

### E-7: Access control (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. with no password in `airplay` mode: `curl -s -o /dev/null -w '%{http_code}' -X POST http://walkman.local/api/settings -d '{}'`; after setting a password repeat without and with `-u`
- **Expected**: 403 without a password configured outside setup mode; 401 without credentials, 200 with.

### E-8: Update page (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. upload `aka_walkman.bin` and `.sig` through `/api/update`
- **Expected**: `ota: update ok` in the log (the same checks as ticket 029).

### E-9: Memory (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "status" "mode set setup" "status" "mode set local" "status"`
- **Expected**: internal heap with the web stack up is at most 122880 bytes lower and returns within 8192 bytes after leaving.

## Edge case checks

### E-10: Interrupted upload and no card (covers edge:upload)
- **Type**: human
- **Steps**:
  1. Cancel an upload halfway; remove the card and call the list API
- **Expected**: partial file absent; 503 `no card`.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2 |
| FR-2 | E-3, E-4 |
| FR-3 | E-5, E-6 |
| FR-4 | E-7 |
| FR-5 | E-8 |
| NFR-1 | E-9 |
| edge:upload | E-10 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-10 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
