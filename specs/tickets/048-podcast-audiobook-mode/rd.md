# 048: Podcast and audiobook mode

**Status:** ready

## Summary
Per-file remembered positions, playback speed with pitch preserved, chapter marks and quick skip for files in `Podcasts` and `Audiobooks` folders.

## Why
Long spoken-word files need resume, speed and chapters.

## User stories
- As a listener, I want to continue a book where I left off and play it at 1.25×.

## Functional requirements
- **FR-1**: Files under `/sdcard/Podcasts` and `/sdcard/Audiobooks` (and any folder containing a `.spoken` marker file) are in spoken mode: the position is saved every 15 s and on pause/stop in `/sdcard/.aka/positions.db` keyed by path and size; opening the file resumes there (rewinding 5 s); a file played to within 30 s of the end is marked finished.
- **FR-2**: Playback speed 0.75, 1.0, 1.25, 1.5, 1.75, 2.0 with pitch preserved (a WSOLA/Sonic-style time stretcher in `aka_dsp`); a 1 kHz tone at 1.5× keeps its pitch within 2 %; supported at 44.1/16 and 48/16 sources up to 2.0× (higher-rate files are not stretched and the setting is ignored with `speed: unavailable`).
- **FR-3**: Chapters from M4B/MP4 chapter tracks, MP3 `CHAP` frames and CUE sheets are listed in a Chapters screen; keys: MX2/MX3 long press = previous/next chapter; short press with the speed screen skips back 15 s and forward 30 s.
- **FR-4**: A spoken-mode library view lists items with progress bars (`[###---]`) and a `new` marker.
- **FR-5**: Console: `speed <x>`, `chapters`, `skip <sec>`.

## Non-functional requirements
- **NFR-1**: Time stretching at 2.0× uses at most 35 % of core 1.

## Edge cases & error handling
- File changed size: position ignored.
- No chapters: skip keys use 15/30 s.

## Out of scope
- Podcast feed downloading

## Affected areas
- `firmware/aka_walkman/components/aka_spoken/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_spoken: owned by other tickets

## Dependencies
- 015, 017, 022, 024

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Resume rewind 5 s; Skip 15 s back and 30 s forward
