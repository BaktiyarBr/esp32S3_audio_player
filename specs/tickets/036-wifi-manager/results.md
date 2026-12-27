# 036-wifi-manager results

A-1 | PASS | specs/tickets/036-wifi-manager/evidence/A-1-build.log (clean build from defaults of 45d55b7 exit 0, no compiler warnings)
A-2 | PASS | specs/tickets/036-wifi-manager/evidence/A-2-host-tests.log (145/145 host tests)
E-1 | PASS | specs/tickets/036-wifi-manager/evidence/board-join-1.log to board-join-10.log (up and clock synced=1 in 10 of 10 boots)
E-2 | HUMAN | failover needs two networks, one of which is switched off
E-3 | PASS | specs/tickets/036-wifi-manager/evidence/board-E-3.log (saved, joined, access point closed, mode back to local); the user saw the page open by itself and list networks
E-4 | PASS | specs/tickets/036-wifi-manager/evidence/board-join-1.log (walkman.local resolves to the player's address)
E-5 | PASS | specs/tickets/036-wifi-manager/evidence/E-5-E-9-wifi-tests.log (password shows as ***, ninth network replaces the longest unused, 64 characters rejected)
E-6 | PASS | specs/tickets/036-wifi-manager/evidence/board-join-1.log to board-join-10.log (up after 2476 to 4518 ms; NFR-1: 8 s)
E-8 | PASS | specs/tickets/036-wifi-manager/evidence/board-boot-lcd1.png (the Wi-Fi row; state=off at boot in board-boot.log)
E-9 | PASS | specs/tickets/036-wifi-manager/evidence/E-5-E-9-wifi-tests.log (the tests send the messages that aka_wifi_acquire/release post, not the two calls themselves)
E-7 | PASS | specs/tickets/036-wifi-manager/evidence/board-E-7.log (auth failed, no crash, echo shows ***)
R-1 | PASS | specs/tickets/036-wifi-manager/evidence/A-2-host-tests.log (145/145; see the note below)
R-2 | PASS | specs/tickets/036-wifi-manager/evidence/board-boot.log (boot ok, no panic)

R-1: two `aka_screen_library` tests fail when `TMPDIR` contains `..` (they use it
for card paths, which may not contain it); with a plain path they pass. On a
loaded computer `aka_spoken.test_spoken` once ran into its 30 s limit (2.5 s
alone).

E-5 and E-9 were checked by the tester at b78d18a. The join logic and its tests
changed since; A-1, A-2 and R-1 were run again on 45d55b7.

## Which image each board check ran on

| Image | Checks |
|---|---|
| 45d55b7 (on the board now) | R-2, E-8, password echo, absent network |
| f8e0c80 | E-1, E-4, E-6, E-7, FLAC and DSD128 while joined |
| 27d28cd | E-3 |

45d55b7 differs from f8e0c80 only in which access point is tried after a join on
the stored channel got no answer. The board does not reach that path; host tests
cover it.

## What the board turns found and what changed

- An absent saved network was reported as `not connected` when a hidden network
  was nearby. Fixed.
- A join ended with `network not found` (reason 201) in some boots although the
  network was there. The router's beacon interval is 204.8 ms and a search
  listened 120 ms per channel. A join now listens 300 ms per channel, a search
  that shows no saved network is repeated, a network that is there is tried
  twice, and the last network is joined on its stored channel without a search.
  Before: failures in 3 of 5 boots (first image), then 2 of 5 boots needing 7.3
  and 16.6 s (27d28cd, `run27d28cd-board-join-*.log`). After: 10 of 10, all but
  one in under 3 s. With Bluetooth on, the driver allows no other listening time.
- The clock was often not set when `wifi connect` returned: SNTP waited a random
  0 to 5 s before asking. That delay is off.
- An absent saved network is reported after 11 s (`board-nonet.log`).

## Internal RAM (bytes, free / largest free block)

Static, against a build of main at a9a22fe: 201523 used with Wi-Fi, 190767
without (+10756).

Joined to the network, image f8e0c80, underruns in brackets:

| State | Idle | Playing FLAC | Playing DSD128 |
|---|---|---|---|
| Joined to the network | 81283 / 31744 | 49743 / 31744 (0) | 56939 / 31744 (0) |

The setup network open and Wi-Fi off were measured on image 59f4889, **before**
the card buffer fix from main, and not again. DSD128 underruns in this table no
longer hold (joined to the network they went from 246 to 0).

| State (boot with nothing to resume) | Idle | Playing FLAC | Playing DSD128 |
|---|---|---|---|
| Wi-Fi never used | 129407 / 55296 | 65303 / 31744 (0) | 72495 / 31744 (0) |
| Access point on | 76299 / 31744 | 44975 / 31744 (0) | 52163 / 31744 (454) |
| Wi-Fi used, then off | 123283 / 31744 | 91951 / 31744 (0) | 90955 / 31744 (440) |
| Bluetooth on, Wi-Fi never used | 104043 / 38912 | 39947 / 31744 (0) | 47143 / 31744 (35) |
| Bluetooth and access point | 51251 / 31744 | 19927 / 16384 (0) | 27135 / 25600 (459) |

## Open

- On image 59f4889, after a boot that resumed a paused track, playback did not
  start with Bluetooth and the setup network on (`ESP_ERR_NO_MEM` opening I2S,
  `run1-board-play-*-ap-ble.log`). The card buffer fix from main is meant for
  this; not checked again.
- Not checked on the board: two access points with one name, and failover (E-2).
- With two access points of one name, the stronger one silent: if the join on the
  other one fails at once, its one retry searches all channels and can pick the
  silent one again (one more wait of up to 10 s).
- A hidden network that gave no answer is not tried again until the next round.

The board turn's settings, queue and volume were put back, and the saved network
was forgotten.
