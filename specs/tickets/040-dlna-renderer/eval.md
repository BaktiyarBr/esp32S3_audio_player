# 040: DLNA/UPnP media renderer: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: SSDP discovery (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset
  2. `firmware/aka_walkman/tools/hwlog.sh -f 60 "wifi connect" "mode set airplay"`
  3. `python3 -c "import socket;s=socket.socket(2,2);s.settimeout(3);s.sendto(b'M-SEARCH * HTTP/1.1\r\nHOST:239.255.255.250:1900\r\nMAN:\"ssdp:discover\"\r\nMX:2\r\nST:urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n',('239.255.255.250',1900));print(s.recv(2048).decode())"`
- **Expected**: a response with `LOCATION:` and `MediaRenderer`.

### E-2: Play a URL (covers FR-2, FR-3, NFR-1)
- **Type**: CLI
- **Steps**:
  1. serve the fixtures: `python3 -m http.server 8000 --directory $TMPDIR/sd &`
  2. `upnp-client --pretty call-action <location> AVTransport/SetAVTransportURI InstanceID=0 CurrentURI=http://<host-ip>:8000/test.flac CurrentURIMetaData=''` then `AVTransport/Play InstanceID=0 Speed=1`
- **Expected**: log has `dlna: play url=` and `play: start`; time from Play to the first audio frames under 2 s.

### E-3: Transport and volume (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. call `Pause`, `Seek Unit=REL_TIME Target=00:00:05`, `GetPositionInfo`, `SetVolume DesiredVolume=40`, `GetVolume`
- **Expected**: states change; position about 5 s; `GetVolume` returns 40.

### E-4: Protocol info (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. call `ConnectionManager/GetProtocolInfo`
- **Expected**: the answer contains `audio/flac` and `audio/mpeg`.

### E-5: Events (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test: subscribe, change state, parse the NOTIFY body
- **Expected**: NOTIFY carries `LastChange` with `TransportState`.

### E-6: Coexists with AirPlay (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `avahi-browse -rt _airplay._tcp` plus the SSDP query in mode `airplay`
- **Expected**: both answer at the same time.

## Edge case checks

### E-7: Bad URL (covers edge:url)
- **Type**: CLI
- **Steps**:
  1. `SetAVTransportURI` with `http://127.0.0.1:1/x.flac` then `Play`
- **Expected**: `dlna: fetch failed` and state `STOPPED`; board keeps running.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2, E-3, E-4 |
| FR-3 | E-2 |
| FR-4 | E-5 |
| FR-5 | E-6 |
| NFR-1 | E-2 |
| edge:url | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
