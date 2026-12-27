# 036-wifi-manager results

A-1 | PASS | specs/tickets/036-wifi-manager/evidence/A-1-build.log (clean build from defaults of 27d28cd exit 0, no compiler warnings)
A-2 | PASS | specs/tickets/036-wifi-manager/evidence/A-2-host-tests.log (145/145 host tests)
E-1 | FAIL | specs/tickets/036-wifi-manager/evidence/board-E-1.log (two join attempts ended with reason 201, network not found)
E-2 | HUMAN | failover needs two networks, one of which is switched off
E-3 | PASS | specs/tickets/036-wifi-manager/evidence/board-E-3.log (saved, joined, access point closed, mode back to local); the user saw the page open by itself and list networks
E-4 | FAIL | specs/tickets/036-wifi-manager/evidence/board-E-1.log (not exercised: walkman.local was asked for while the player had no connection)
E-5 | PASS | specs/tickets/036-wifi-manager/evidence/E-5-E-9-wifi-tests.log (password shows as ***, ninth network replaces the longest unused, 64 characters rejected)
E-6 | PASS | specs/tickets/036-wifi-manager/evidence/board-E-6.log (up 7334 ms after connecting; NFR-1: 8 s)
E-8 | PASS | specs/tickets/036-wifi-manager/evidence/board-boot-lcd1.png (the Wi-Fi row; state=off at boot in board-boot.log)
E-9 | PASS | specs/tickets/036-wifi-manager/evidence/E-5-E-9-wifi-tests.log (the tests send the messages that aka_wifi_acquire/release post, not the two calls themselves)
E-7 | FAIL | specs/tickets/036-wifi-manager/evidence/board-E-7.log (the join ended with reason 201, so the wrong password was never tried; echo shows ***, no crash)
R-1 | PASS | specs/tickets/036-wifi-manager/evidence/A-2-host-tests.log (145/145; see the note below)
R-2 | PASS | specs/tickets/036-wifi-manager/evidence/board-boot.log (boot ok, no panic)

R-1: two `aka_screen_library` tests fail when `TMPDIR` contains `..` (they use it
for card paths, which may not contain it); with a plain path they pass. On a
loaded computer `aka_spoken.test_spoken` once ran into its 30 s limit (2.5 s
alone).

E-5 and E-9 were checked by the tester at b78d18a. After that, main was merged up
to 046 and two changes made (no light sleep while Wi-Fi is wanted; the reason
reported for an absent network). A-1, A-2 and R-1 were run again.

## Board turns (image 59f4889)

The verdicts are in `evidence/board-verdicts.txt`. The checks without a network
all pass after one fix. With the user's network E-3 and E-6 pass; E-1 and E-7 do
not, see open problem 3.

- Found on the board and fixed: with a hidden network nearby, an absent saved
  network was reported as `not connected` instead of `no saved network in reach`.
- The access point is up 201 ms after the mode switch (NFR-1: 3 s).
- Three setup on/off cycles leave the same free RAM (`board-setup.log`, measured
  on the image before the fix, which does not touch that path).
- The password of `wifi add` is echoed as `***`.
- Settings, queue and volume were put back. The image stays on the board, with no
  network saved.

The first run is kept as `evidence/run1-*`. Its boots resumed a paused track.

## Internal RAM (bytes, free / largest free block)

The tables were measured on image 59f4889, before the card buffer fix from main.

Static, image 27d28cd against a build of main at a9a22fe: 201523 used with
Wi-Fi, 190767 without (+10756).

Boot with nothing to resume, underruns of one run in brackets:

| State | Idle | Playing FLAC | Playing DSD128 |
|---|---|---|---|
| Wi-Fi never used | 129407 / 55296 | 65303 / 31744 (0) | 72495 / 31744 (0) |
| Access point on | 76299 / 31744 | 44975 / 31744 (0) | 52163 / 31744 (454) |
| Wi-Fi used, then off | 123283 / 31744 | 91951 / 31744 (0) | 90955 / 31744 (440) |
| Bluetooth on, Wi-Fi never used | 104043 / 38912 | 39947 / 31744 (0) | 47143 / 31744 (35) |
| Bluetooth and access point | 51251 / 31744 | 19927 / 16384 (0) | 27135 / 25600 (459) |
| Joined to the network | 89555 / 31744 | 58119 / 31744 (0) | 57115 / 31744 (246) |

Boot that resumed a paused track:

| State | Idle | Playing FLAC | Playing DSD128 |
|---|---|---|---|
| Wi-Fi never used | 96451 / 31744 | not run | 72491 / 31744 (1) |
| Access point on | 43403 / 31744 | 12207 / 8704 (0) | 19383 / 16384 (10) |
| Bluetooth and access point | 18351 / 17408 | does not start | does not start |

Looking for a network (station, none in reach): 91331 / 31744, with Bluetooth
64887 / 31744.

## Open problems

1. **Playback fails with Bluetooth and the access point on after a boot that
   resumed a paused track**: `i2s ... allocate DMA buffer failed`,
   `ESP_ERR_NO_MEM` (`run1-board-play-*-ap-ble.log`).
2. **DSD128 underruns heavily once Wi-Fi has run**, also after it is off again,
   until the next boot. The player reads the card through a 32768 byte internal
   buffer (`components/aka_codec/aka_src_file.c`) and takes PSRAM without a word
   when there is no such block. After Wi-Fi the largest block is 31744. The
   player then takes about 32 KB less internal RAM, which fits this. The file is
   another ticket's, so it is unchanged.

3. **Joining the saved network sometimes fails with reason 201** (network not
   found) although it is there at -50 dBm: it connected in E-3, E-6 and both RAM
   runs, and failed three times in the E-1 and E-7 boots. The player then waits
   30 s. The cause is not proven. The network's beacon interval is 204.8 ms,
   longer than the default 120 ms an active scan listens on a channel, so one
   lost probe answer can hide it. Setting `failure_retry_cnt` for the join, so
   that the driver scans once more before giving up, is the likely fix.

   Changed in 27d28cd, **not yet checked on the board**: the last network is
   joined again on its channel without a search; a search that shows no saved
   network is repeated with 300 ms per channel (not with Bluetooth on, where the
   driver refuses other times); a network that is there is tried twice.
   `failure_retry_cnt` is not used. Problem 2 is addressed by the card buffer fix
   from main, which is merged; also not measured again.

## Network checks without a password on the computer

The board scripts are in `.job/board/` of the ticket's worktree (not committed).

1. `run.sh phone_checks.py portal`: the player opens its setup network, and the
   network name and password are typed on a phone into the player's own page.
2. `run.sh phone_checks.py saved`: E-1, E-4, E-6 and E-7 with that saved network.

If a password has to be typed into the computer instead, the user runs
`run.sh user_checks.py network` in their own terminal (hidden prompts).
