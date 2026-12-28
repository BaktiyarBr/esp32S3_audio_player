# 056: All other screens in both looks

**Status:** ready

## Summary
Library, queue, playlists, search, radio, spoken, lyrics, MPD, DLNA, Wi-Fi, web password, Bluetooth, phone, USB, update, headphone profiles, system info, alarm and sleep move to the kit of ticket 054.

## Why
Any screen left behind would look like the old player.

## User stories
- As a listener, I want the whole player in the look I chose.

## Functional requirements
- **FR-1**: Every list must use `aka_look_rows`, every message or state `aka_look_notice`, every question `aka_look_confirm`, search and name entry `aka_look_picker`, the running sleep timer `aka_look_progress`.
- **FR-2**: Tracks show their length at the right, the queue `NOW` or the position, stations `LIVE`. Every other piece of information that a screen shows today must still be there, as a row or in the text.
- **FR-3**: Lyrics must draw as `lyrics` in `design/lcd/looks.js`.
- **FR-4**: The Bluetooth passkey (`123 456`) and the time of a ringing alarm must be posters in both looks, with the hint what to do.
- **FR-5**: Keys, actions, timing and console commands of all these screens must stay as they are.

## Non-functional requirements
- None

## Edge cases & error handling
- Empty lists, loading and no answer: a notice, as today's text.
- A long name or message scrolls to its end.
- An alarm still comes on top of everything.

## Out of scope
- Jump by letter (057)
- New functions of any screen
- `aka_screen_animation`

## Affected areas
- `firmware/aka_walkman/components/screens/`: `aka_screen_library`, `aka_screen_stations`, `aka_screen_spoken`, `aka_screen_lyrics`, `aka_screen_mpd`, `aka_screen_bluetooth`, `aka_screen_sysinfo`, `aka_screen_alarm`: drawing and host tests
- `firmware/aka_walkman/components/`: `aka_dlna`, `aka_wifi`, `aka_web`, `aka_ams_ancs`, `aka_usb_audio`, `aka_usb_msc`, `aka_ota`, `aka_headphones`: only their screen files and host tests
- `firmware/aka_walkman/tests/golden/`: new pictures; `albums.txt`, `stations_test.txt`, `alarm_screen.txt` go

## Do not touch
- `design/lcd/`: the reference design; read and run it, do not change it
- `firmware/recovery/`, `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`, KiCad files
- Every other component than the ones under Affected areas: owned by other tickets

## Dependencies
- 054

## Decisions made
- **Agreed with the user**: Two looks ship: Cassette (default) and Loud type, chosen in Settings; the old text look is removed
- **Agreed with the user**: Lists get jump-by-letter (ticket 057)
- **Agreed with the user**: Motion setting: Auto / On / Off; Auto moves only while the backlight is on
- **Agreed with the user**: The mock-up in `design/lcd/` is the design; the Night drive design is not built
- **Decided by the ticket writer**: Lists have no title and no counter; the mark at the right edge shows the position
- **Decided by the ticket writer**: The speed of a spoken file shows as a toast
