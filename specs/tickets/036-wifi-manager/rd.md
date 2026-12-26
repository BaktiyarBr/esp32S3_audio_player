# 036: Wi-Fi manager, setup portal, mDNS and time

**Status:** ready

## Summary
Component `aka_wifi` connects to saved networks with failover, runs a hotspot with a captive portal for first setup, advertises `walkman.local`, and sets the clock by NTP.

## Why
All network features need reliable connectivity and an easy setup without an app.

## User stories
- As the owner, I want to give the player my Wi-Fi once without any app.

## Functional requirements
- **FR-1**: Up to 8 saved networks in NVS (a ninth replaces the one unused for longest) (passwords stored but never logged); `wifi add <ssid> <pass>`, `wifi list` (SSIDs only), `wifi forget <n|all>`, `wifi connect`, `wifi off`, `wifi status` (`wifi: state=<off|connecting|up> ssid=<s> ip=<a> rssi=<n>`); connection tries saved networks in order of last success and fails over when one is lost (reconnect within 15 s).
- **FR-2**: Setup mode (`mode set setup` or automatically when no saved network exists in a network mode): the player starts a WPA2 access point `aka_walkman-<last 4 of MAC>` with a new random 8-digit password shown on the display (and as `wifi: ap ssid=<s>` without the password in the log) with a captive portal web page (a minimal HTML form served from the assets partition) that lists nearby networks and saves the choice; after saving it joins that network and the AP stops.
- **FR-3**: mDNS advertises `walkman.local` with services `_http._tcp` (port 80); NTP (`pool.ntp.org`) sets the system time at each connection; `time` prints `time: <ISO 8601> synced=<0|1>`.
- **FR-4**: Wi-Fi is off in `local` mode unless something asks for it: `wifi connect` (until `wifi off` or the next mode change), or `aka_wifi_acquire(reason)`/`aka_wifi_release(reason)` for short background jobs (scrobbling, daily time sync), which switch it off again after the last release. Modem sleep is on when idle and off during streaming.
- **FR-5**: Wi-Fi settings appear in the settings menu: `Wi-Fi` on/off and `Forget networks`.

## Non-functional requirements
- **NFR-1**: Association within 8 s on a good signal; AP up within 3 s of entering setup mode.

## Edge cases & error handling
- Wrong password: `wifi: auth failed`, tries the next network.
- No network visible: retries every 30 s without busy loops.
- Passwords longer than 63 characters rejected.

## Out of scope
- Web UI beyond the portal page (037)
- Ethernet

## Affected areas
- `firmware/aka_walkman/components/aka_wifi/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_wifi`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)
- 022 (UI framework)
- 025 (settings registry)
- 035 (mode manager)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Setup access point is WPA2 with a password on the display, so home Wi-Fi credentials are not sent in the clear; one-shot Wi-Fi in local mode; Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset; AP name format `aka_walkman-XXXX`
