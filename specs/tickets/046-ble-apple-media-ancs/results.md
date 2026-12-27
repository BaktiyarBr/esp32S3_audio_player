# 046-ble-apple-media-ancs results

A-1 | PASS | specs/tickets/046-ble-apple-media-ancs/evidence/A-1.log (e5d7622: build exit 0, 0 compiler warnings)
A-2 | PASS | specs/tickets/046-ble-apple-media-ancs/evidence/A-2.log (132 host tests: 130 passed in the full run, 2 of other components timed out under load and pass run again)
E-1 | PASS | specs/tickets/046-ble-apple-media-ancs/evidence/A-2.log (aka_ams_ancs.test_ams)
E-2 | PASS | specs/tickets/046-ble-apple-media-ancs/evidence/A-2.log (aka_ams_ancs.test_ancs)
E-3 | HUMAN | play/pause, next and volume with an iPhone: left to the user
E-4 | HUMAN | title and artist follow the iPhone's track changes: left to the user
E-5 | HUMAN | call notice with an iPhone: left to the user
E-6 | PASS | specs/tickets/046-ble-apple-media-ancs/evidence/E-6.log (e5d7622 on the board: 127275 before, during and after ble ams on/off; see below)
E-7 | HUMAN | `Phone idle` after music is stopped on the iPhone: left to the user
R-1 | PASS | specs/tickets/046-ble-apple-media-ancs/evidence/A-2.log
R-2 | PASS | specs/tickets/046-ble-apple-media-ancs/evidence/E-6.log (boot ok, no panic line)

## E-6, what was measured

No iPhone was connected. `heap_int_free` from `status`, image e5d7622:

| reading | bytes |
|---|---|
| after boot, before `ble on` | 152627 |
| after `ble on` and `ble ams on` | 127275 |
| after each of three `ble ams off` | 127275 |
| after each later `ble ams on` | 127275 |
| after `ble off` | 151927 |

E-6 is judged against the reading before `ble ams on` (127275, difference 0).
Against the reading before `ble on` the difference is 25352 bytes: that is
Bluetooth itself, which `ble ams off` leaves on. AMS is on by default, so the
first `ble ams on` changes nothing. Its buffers are in PSRAM, which gets about
4 KB back at each `ble ams off`.

Other readings:

| state | bytes | log |
|---|---|---|
| Bluetooth on, tone playing | 89863 | specs/tickets/046-ble-apple-media-ancs/evidence/X-tone.log |
| Bluetooth on, FLAC file playing, AMS on and then off | 63163, 63163 | specs/tickets/046-ble-apple-media-ancs/evidence/X-phone.log |

## Checks on the board beyond eval.md (no iPhone)

specs/tickets/046-ble-apple-media-ancs/evidence/X-phone.log and X-screen1..3.png: the Phone menu entry, `Phone idle`, the
keys going to the phone's session and back to a local file, `Phone is off`, the
four alert rows in Settings, AMS still on after a restart, no underruns. That run
used the sources of e5d7622 before they were committed (version 52ae7f6-dirty).

After the turn: specs/tickets/046-ble-apple-media-ancs/evidence/restore.log (the 23 settings the player lists are as before),
specs/tickets/046-ble-apple-media-ancs/evidence/nvs-compare.log (one entry added, `aka_settings/ams`; none removed or
changed), specs/tickets/046-ble-apple-media-ancs/evidence/final.log (boot ok, Bluetooth off, volume 30, autooff 0, no bonds).
The board is left with this ticket's image in ota_0.

## Not checked

The discovery, subscriptions, notifications and commands have never run against
an iPhone, or any other AMS or ANCS server.

## For a later clean-up: how this hooks into 030's Bluetooth component

`components/aka_ble` is unchanged. The component `aka_ams_ancs` does this instead:

- Kconfig `AKA_AMS_ANCS` does `select BT_NIMBLE_ROLE_CENTRAL` and
  `select BT_NIMBLE_GATT_CLIENT`, which `aka_ble`'s defaults leave off.
- Linker `--wrap=nimble_port_run` (CMakeLists.txt, `aka_phone_link.c`): sets the
  link up inside `aka_ble`'s host task.
- Linker `--wrap=aka_console_register` (CMakeLists.txt, `aka_phone_console.c`):
  adds `ams` to the `ble` command and replaces its help text.

If `aka_ble` stops calling either function, the build still succeeds. The
player then logs an error: `not hooked into the Bluetooth host` when Bluetooth
comes on, or `there is no `ble` command` at boot. Neither appeared on the board.
