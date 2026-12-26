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
- **FR-2**: State saving: position and queue index are written every 10 s while playing on pause, and in a shutdown handler (`AKA_SHUTDOWN`, priority 0, so it runs before the player stops).
- **FR-3**: Resume: at boot, if the setting `resume` is on (default on), the player restores volume, EQ, queue and track and seeks to the saved position (accuracy within 1 s) but starts paused; log `settings: resume file=<path> pos_ms=<n>`.
- **FR-4**: Settings menu screen with items: Volume, EQ preset, Gain, ReplayGain, Backlight, Contrast, Auto-off, Resume, Gapless, About; changing an item applies at once and saves.
- **FR-5**: Factory reset (`settings reset` and a menu item with a confirm popup) erases the NVS namespace and `queue.txt`, then reboots with defaults.
- **FR-6**: Display/language: UI strings come from a string table (English only now) so a language can be added later without code changes.
- **FR-7**: Registration: `AKA_SETTING(key, type, default, min, max, flags)` declares a setting and `AKA_SETTING_ITEM(key_or_screen, label, order)` adds a row to the settings menu, both from any component without editing this one. Each change posts `AKA_EVENT_SETTING_CHANGED` with the key. Settings with the flag `SECRET` are write-only: `settings get`, `settings list`, logs and APIs show `***`.

## Non-functional requirements
- **NFR-1**: Writing settings never blocks the audio task.

## Edge cases & error handling
- NVS full or corrupt: log `settings: nvs error`, use defaults, keep running.
- Saved file missing at resume: skip resume, log `settings: resume skipped`.
- Unknown key: `ERR unknown key`.

## Out of scope
- Wi-Fi and Bluetooth settings (tickets 036 and 030 register their own items through FR-7)

## Affected areas
- `firmware/aka_walkman/components/aka_settings/`: new component
- `firmware/aka_walkman/components/screens/aka_screen_settings/`: menu screen

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_screen_settings`, `aka_settings`: owned by other tickets

## Dependencies
- 003 (SD mount)
- 005 (DAC driver)
- 015 (player and session interface)
- 016 (gapless option)
- 019 (DSP and volume)
- 020 (LCD)
- 022 (UI framework)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Resume starts paused so the player never starts loud by surprise; Save interval 10 s
