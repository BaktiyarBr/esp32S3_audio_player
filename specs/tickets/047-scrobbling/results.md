# 047-scrobbling results

A-1 | PASS | specs/tickets/047-scrobbling/evidence/build.txt (build of 9217f30 exit 0, 0 compiler warnings)
A-2 | PASS | specs/tickets/047-scrobbling/evidence/host-all.txt (150/150 host tests, the new scrobbler tests among them)
E-1 | PASS | specs/tickets/047-scrobbling/evidence/host-scrobble.txt (test_rule: 20 s, half of 3 min, 4 min of 10 min, seek, pause, replay)
E-2 | PASS | specs/tickets/047-scrobbling/evidence/board-offline.log (queued ms=16, one entry in the file, no Wi-Fi; run with `scrobble_fast`, see below)
E-3 | PASS | specs/tickets/047-scrobbling/evidence/board-submit.log and server-submit.log (submit n=1 service=lb ok=1, listen received, queue empty, no token in either log; see below)
E-4 | PASS | specs/tickets/047-scrobbling/evidence/host-scrobble.txt (test_signature_of_the_documented_example)
E-5 | PASS | specs/tickets/047-scrobbling/evidence/host-scrobble.txt (test_back_off_of_1_5_and_30_minutes)
E-6 | PASS | specs/tickets/047-scrobbling/evidence/host-scrobble.txt (test_5001_entries_drop_the_oldest, `queue full dropped=1`)
E-7 | PASS | specs/tickets/047-scrobbling/evidence/host-scrobble.txt (test_no_clock_gives_no_start_until_it_is_set, test_the_time_is_stamped_once_the_clock_is_set)
R-1 | PASS | specs/tickets/047-scrobbling/evidence/host-all.txt (150/150)
R-2 | PASS | specs/tickets/047-scrobbling/evidence/board-offline.log (boot ok, no panic, underruns=0)

## How E-2 and E-3 differ from eval.md

- **Setting names.** A setting's name has at most 15 characters, so
  `scrobble_test_fast` is `scrobble_fast` and `scrobble_base_url` is
  `scrobble_url`. E-2 ran with the new name.
- **Network.** E-3 used the network already saved on the player, not
  `AKA_TEST_SSID` / `AKA_TEST_PASS`; no `wifi_*` setting was written.
- **Order.** The scrobbler sent the queued play as soon as Wi-Fi was up, so the
  later `scrobble flush` answered `queue empty`.
- Every submission went to `tools/fake_scrobble_server.py` on the computer, with
  made-up tokens. Nothing was sent to Last.fm or ListenBrainz.

## Which image each board log is from

- **The built image (9217f30):** board-before, board-prepare, board-offline,
  board-submit, board-music, board-tls, board-drain.
- **A throwaway test image (not committed):** 9217f30 plus a test certificate
  authority in the certificate bundle and an `rm-queue` console command. Logs
  board-rerun, board-https, board-bt-on, board-bluetooth, board-remove,
  board-resume-off, board-now, board-restore, board-after. It prints the same
  version as the built image.
- **The 036 image, put back:** board-036.
- `evidence/board-verdicts.txt` has every board verdict. Its one FAIL (X-lowmem)
  is a check beyond eval.md, explained under Bluetooth below.

## HTTPS and mbedTLS in PSRAM

All of mbedTLS's memory now comes from PSRAM, for the whole firmware.

- Wi-Fi joins the saved network (WPA2-PSK) with it, on both images.
- The built image **refuses** a server whose certificate no known authority
  signed: nothing reached the server, the entry stayed queued (board-tls).
- The test image **completes** HTTPS requests to that server, through the same
  code: two plays to each service, "now playing" to each, the Last.fm signature
  accepted, while FLAC played (board-https, server-https). So a full handshake
  and request work on the board. A successful request against a public
  authority from the built image was **not** made: it would mean sending
  something to a server outside this computer.

## Internal RAM around requests (bytes)

`status` counts the DMA-capable internal memory. The scrobbler's own lines
(free / largest block / lowest since boot) also count about 7 KB of RTC memory.

| State | `status` before | During requests (scrobbler) | `status` after |
|---|---|---|---|
| Stopped, Wi-Fi never used | 120251 / 47104 | | |
| Wi-Fi on, not playing, HTTP | | 83971 / 31744 / 51664 | |
| Wi-Fi on, FLAC, HTTP | | 52519 / 31744 / 39740 | 49431 / 31744 |
| Wi-Fi off, FLAC, the scrobbler switches it on, HTTP | 88595 / 31744 | 52503 to 52555 / 31744 / 39740 | 83235 / 31744 |
| Same, HTTPS accepted (test image) | 88571 / 31744 | 49103 to 49219 / 31744 / 39740 (`status` 41207) | 82991 / 31744 |
| **Bluetooth on**, FLAC, HTTPS (test image) | 63239 / 31744 | 24095 to 24203 / 15872 / 23328 (`status` 16247 / 15872) | 57847 / 23552 |

Underruns were 0 in every run, and no run panicked or ran out of memory.

## Bluetooth on

- With Bluetooth advertising (no device connected) and FLAC playing, Wi-Fi came
  on, both services were sent over HTTPS, and Wi-Fi went off again, twice.
- The scrobbler leaves Wi-Fi off below 60 KB free. That was **not reached** on
  the board, so this path is not confirmed there. Its count includes about 7 KB
  of RTC memory that Wi-Fi's buffers cannot use, so it acts at about 53 KB of
  what `status` shows.
- A request is refused below 24 KB free. Free memory with Bluetooth, Wi-Fi and
  music was close to that (about 24 KB with the connection open), so in a
  heavier state a submission may wait for a later try. Entries are kept.
- X-lowmem failed for that reason: its assumption that Bluetooth alone leaves
  too little memory was wrong.

## Size

Against main before this ticket: the app is 174208 bytes larger (2666064 of
6 MB), static internal RAM 1936 bytes larger.

## Not tested

- Real Last.fm and ListenBrainz accounts, and `tools/lastfm_auth.py` against
  Last.fm.
- With mbedTLS in PSRAM: Bluetooth pairing and reconnecting a paired device, the
  signature check of an update (from the card or over BLE), WPA3 joins, and the
  setup network's page. The recovery image was not rebuilt or flashed.
- On the board (host tests only): the 30-minute round and the back-off times, a
  play recorded before the clock was set, the queue limit, a card pulled or
  power lost while the queue is rewritten, auto-off and charger behaviour.

## The board afterwards

The 036 image (45d55b7) is back in app and otadata and boots
(board-036.log). Settings as before (volume 30, auto-off 0, resume 1, Bluetooth
off), no account set, Wi-Fi off, one network saved. The scrobble queue file did
not exist before and was removed. The account settings the checks used are left
stored as empty values, which the 036 image does not read.
