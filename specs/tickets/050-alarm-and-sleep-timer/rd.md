# 050: Alarm clock and sleep timer

**Status:** ready

## Summary
A sleep timer with fade-out and an alarm clock that starts a chosen source with a fade-in; both use the real-time clock set by NTP.

## Why
Listed listening feature.

## User stories
- As a listener, I want music to stop by itself after I fall asleep and to wake me in the morning.

## Functional requirements
- **FR-1**: Sleep timer: menu choices 5, 15, 30, 45, 60, 90, 120 minutes and `end of track` (the console accepts 1-180); during the last 30 s the volume fades to zero, then playback pauses and (setting) the player powers off; `sleep <min|track|off>` prints `sleep: stops at <time>`; `sleep` without argument prints the same line; the remaining time shows in the menu item `Sleep timer`, and a toast appears when the fade starts.
- **FR-2**: Alarm: up to 3 alarms with time, days of the week, source (a playlist, folder, radio station or last track) and volume; at the alarm time the player starts the source with a 60 s fade-in to the alarm volume; `alarm add <hh:mm> <days> <source> <vol>`, `alarm list`, `alarm off <n>`; an alarm screen in the menu, with the text `needs power on`.
- **FR-3**: Snooze: any key during the alarm snoozes 9 minutes; long press on select stops it. After 60 minutes it stops by itself.
- **FR-4**: Time keeping: the clock comes from NTP (ticket 036; in local mode synced once a day and before arming the first alarm through `aka_wifi_acquire`) and from the RTC time kept across light sleep; **the alarm works when the player is on, paused or in standby sleep; after a real power off (KILL cut) there is no clock and no alarm**, and the menu says so; if the time was never synced the alarm cannot be set (`ERR time not set`).
- **FR-5**: At alarm time the player wakes from light sleep (ticket 027) and powers the DAC up before starting.

## Non-functional requirements
- None

## Edge cases & error handling
- Two alarms at the same minute: one fires.
- Time zone: setting `tz` (POSIX string) with the UTC offset applied; daylight saving through the POSIX rule.

## Out of scope
- Wake from power-off (needs hardware)
- Two or more Wi-Fi retries for a radio alarm: if Wi-Fi is not up within 30 s it falls back to the last local track

## Affected areas
- `firmware/aka_walkman/components/aka_clock/`: new component
- `firmware/aka_walkman/components/screens/aka_screen_alarm/`: new screen component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_clock`, `aka_screen_alarm`: owned by other tickets

## Dependencies
- 005 (DAC driver)
- 015 (player and session interface)
- 022 (UI framework)
- 025 (settings registry)
- 027 (sleep states)
- 036 (Wi-Fi)
- 041 (HTTP source)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Fade-out 30 s, fade-in 60 s, snooze 9 min; Documented limit: no alarm from hard power-off
