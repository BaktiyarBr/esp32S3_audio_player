# 030-ble-core-pairing-dfu results

A-1 | PASS | clean build of the code at 0a87380 from default settings: `Project build complete`, 0 compiler warnings
A-2 | PASS | specs/tickets/030-ble-core-pairing-dfu/evidence/A-2.log (121/121 host tests)
E-1 | PASS | specs/tickets/030-ble-core-pairing-dfu/evidence/E-1.log (`ble: advertising name=aka_walkman`; free internal heap 157215, on 131771, off 156319: drop 25444, 896 not returned)
E-2 | PASS | specs/tickets/030-ble-core-pairing-dfu/evidence/A-2.log (aka_ble.test_bonds: 8 kept, forget one and all, 10 s directed then open)
E-3 | HUMAN | pairing a phone, wrong passkey and unpairing: left to the user
E-4 | PASS | specs/tickets/030-ble-core-pairing-dfu/evidence/A-2.log (aka_ble.test_dfu: 1 MB, lost, damaged and interrupted chunks)
E-5 | HUMAN | update sent from a computer with Bluetooth: left to the user
E-6 | PASS | specs/tickets/030-ble-core-pairing-dfu/evidence/E-6.png (`Bluetooth off`, `Paired 0`; dump in evidence/E-6.log)
E-7 | PASS | specs/tickets/030-ble-core-pairing-dfu/evidence/A-2.log (aka_ble.test_dfu: no resume within 60 s discards the image)
R-1 | PASS | specs/tickets/030-ble-core-pairing-dfu/evidence/A-2.log
R-2 | PASS | specs/tickets/030-ble-core-pairing-dfu/evidence/R-2.log (`boot ok`, no Guru Meditation, abort() or panic line)

## Further board checks

- Paired screen: `No devices` (evidence/X-paired.png).
- Bluetooth switched on and off from its menu (evidence/X-menu2.log and
  X-menu2.png). In the first run (X-menu.log) the charging pop-up, which also
  appears without this ticket, took the second knob push; that log still shows
  three on and off cycles with the heap back at 156319.
- Left on over a restart, it advertises again by itself
  (evidence/X-leave-on.log, X-boot-on.log).
- A test tone while advertising: `underruns=0` (evidence/X-boot-on.log,
  X-playing.log). No file on the card was played.

## Free internal RAM on the board

| State | Bytes free | Largest block |
|---|---|---|
| Bluetooth off, not turned on since the start | 157019 | 81920 |
| on, advertising | 131775 | 65536 |
| on, test tone playing | 94375 | 31744 |
| off again after the tone | 156295 | 53248 |

Not measured: with a device connected, during an update, or while a file from
the card plays.

## How the board was used and left

Only `otadata` and the app (ota_0) were written, so where eval.md says
`hwlog.sh -f` the image was written with esptool and `hwlog.sh` was run without
`-f`. The volume was 10 during the checks and is 30 again; Bluetooth is off.
No stored value in NVS was changed or removed. New entries are
`bluetooth=0`, NimBLE's identity key and the radio's calibration data
(evidence/nvs-compare.log). `otadata` reads back as before. The board runs this
ticket's build, version 0.0.30, so that E-3 and E-5 can be done.
