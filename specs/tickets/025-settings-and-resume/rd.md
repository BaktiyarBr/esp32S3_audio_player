# 025: Settings menu, persistence and resume

**Status:** ready

## Summary
A settings store in NVS, the Settings menu screen, resume of the last track and position after power-off, and factory reset.

## Why
The player must remember its state and let the user change options.

## User stories
- As a listener, I want the player to continue where I stopped, with my volume and EQ.

## Functional requirements
- **FR-1**: `aka_settings` stores in NVS: volume, EQ preset and bands, ReplayGain mode, shuffle, repeat, gapless, backlight level and timeout, contrast, auto-off minutes, last queue (up to 200 paths in a file on SD `/sdcard/.aka/queue.txt`), last track index and position in ms. Console: `settings get <key>`, `settings set <key> <value>`, `settings list`.
- **FR-2**: State saving: position and queue index are written every 10 s while playing and on `AKA_EVENT_SHUTDOWN` and on pause.
- **FR-3**: Resume: at boot, if the setting `resume` is on (default on), the player restores volume, EQ, queue and track and seeks to the saved position (accuracy within 1 s) but starts paused; log `settings: resume file=<path> pos_ms=<n>`.
- **FR-4**: Settings menu screen with items: Volume, EQ preset, Gain, ReplayGain, Backlight, Contrast, Auto-off, Resume, Gapless, About; changing an item applies at once and saves.
- **FR-5**: Factory reset (`settings reset` and a menu item with a confirm popup) erases the NVS namespace and `queue.txt`, then reboots with defaults.
- **FR-6**: Display/language: UI strings come from a string table (English only now) so a language can be added later without code changes.

## Non-functional requirements
- **NFR-1**: Writing settings never blocks the audio task.

## Edge cases & error handling
- NVS full or corrupt: log `settings: nvs error`, use defaults, keep running.
- Saved file missing at resume: skip resume, log `settings: resume skipped`.
- Unknown key: `ERR unknown key`.

## Out of scope
- Wi-Fi and Bluetooth settings (tickets 036, 030 add their own items)

## Affected areas
- `firmware/aka_walkman/components/aka_settings/`: new component
- `firmware/aka_walkman/components/aka_screens/settings/`: menu screen

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_settings, aka_screens: owned by other tickets

## Dependencies
- 015, 019, 022, 027 not required

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Resume starts paused so the player never starts loud by surprise; Save interval 10 s
