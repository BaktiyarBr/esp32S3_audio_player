# 037: Web UI, file upload, OTA over Wi-Fi and WebDAV share

**Status:** ready

## Summary
An HTTP server in network and setup modes serving a web UI from the assets partition: settings, EQ, library upload, firmware update and system info; plus a WebDAV server so the iPhone Files app and desktops can copy music to the SD card.

## Why
Provisioning, settings and music transfer from a phone without an app.

## User stories
- As the owner, I want to upload music and change settings from a browser.
- As an iPhone user, I want to copy files with the Files app.

## Functional requirements
- **FR-1**: HTTP server on port 80 (esp_http_server) with pages: Dashboard (now playing, battery, sysinfo), Settings (all settings from ticket 025, writable; SECRET settings are write-only and read as `***`), EQ (10 bands, presets), Files (browse, upload with progress, delete, rename, create folder on `/sdcard`), Update (upload `.bin`+`.sig`, verified and installed by ticket 029), served as static files from the `assets` partition; JSON API under `/api/` documented in `docs/api.md`.
- **FR-2**: Uploads stream to the SD card in 4 KB chunks without buffering the file in RAM; at least 800 kB/s on a good link; paths are normalised and `..` rejected.
- **FR-3**: WebDAV (RFC 4918 class 1: PROPFIND, GET, PUT, DELETE, MKCOL, MOVE, COPY, OPTIONS) at `/dav/` for the SD card, with the same path rules; the iPhone Files app and a Linux `davfs2` or `rclone` mount work.
- **FR-4**: Access control: an optional password (setting `web_password`) protecting writes with HTTP Basic over the local network; default is open writes only in `setup` mode and read-only elsewhere until a password is set; the first password is set from the device screen.
- **FR-5**: OTA through the Update page uses the same verification as the SD update (signature, version, rollback).

## Non-functional requirements
- **NFR-1**: Idle memory of the web stack at most 120 KB internal; the server stops when leaving a network mode.

## Edge cases & error handling
- Upload interrupted: partial file removed.
- SD missing: API returns 503 `no card`.
- File name over 255 bytes or invalid characters: 400.

## Out of scope
- SMB share (WebDAV chosen for iPhone Files)
- Cloud access

## Affected areas
- `firmware/aka_walkman/components/aka_web/`: new component
- `firmware/aka_walkman/assets/web/`: static pages, packed into the assets image (ticket 001)
- `docs/api.md`: API description

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_web`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)
- 003 (SD mount)
- 015 (player and session interface)
- 019 (DSP and volume)
- 025 (settings registry)
- 029 (OTA)
- 036 (Wi-Fi)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Wi-Fi checks use an access point the user provides: set `AKA_TEST_SSID` and `AKA_TEST_PASS` in the shell (never written to files or logs); the check is BLOCKED if they are unset; WebDAV instead of SMB: the iPhone Files app supports it natively and ESP32 has no maintained SMB server
