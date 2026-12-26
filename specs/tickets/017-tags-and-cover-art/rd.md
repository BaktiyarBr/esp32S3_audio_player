# 017: Tags and cover art

**Status:** ready

## Summary
Component `aka_tags` reads metadata and cover art from audio files and exposes them to the player, the library and the UI; cover art is decoded, scaled to 32×32 and dithered to 1-bit for the 84×48 LCD.

## Why
Now-playing and browsing need titles, artists, albums and a thumbnail.

## User stories
- As a listener, I want to see the title, artist, album and cover of what is playing.

## Functional requirements
- **FR-1**: Reads ID3v1 and ID3v2.3/2.4 (MP3, also at the start of FLAC/WAV), Vorbis comments (FLAC, Ogg Vorbis, Opus), APE tags (APEv2: MP3, WavPack, APE), MP4 atoms (M4A). Output struct fields: title, artist, album, album artist, track number and total, disc number and total, year, genre, ReplayGain track/album gain and peak, duration (from the decoder), embedded cover reference.
- **FR-2**: Text encodings ISO-8859-1, UTF-16 (with and without BOM) and UTF-8 are converted to UTF-8; strings are truncated to 127 bytes on a character boundary.
- **FR-3**: Cover art sources, in order: embedded picture (ID3 APIC, FLAC PICTURE, MP4 covr), then `cover.jpg|png`, `folder.jpg|png`, `front.jpg|png` in the track's folder. JPEG (baseline up to 4000×4000, decoded with 1/8 to 1/1 scaling; progressive up to 1500×1500, which needs about 7 MB) and PNG up to 1500×1500 are decoded in PSRAM, scaled to 32×32 (area average, aspect kept with black bars) and dithered with Floyd-Steinberg into a 128-byte bitmap.
- **FR-4**: Console `tags <path>` prints `tags: title=<> artist=<> album=<> track=<n>/<m> year=<> genre=<>` and, when a cover exists, `cover: src=<embedded|folder> 32x32 crc32=<hex>`, then `OK`.
- **FR-5**: `tools/dither_ref.py <image> ` produces the reference 128-byte bitmap and its CRC-32 with the same algorithm, used by checks. A missing cover logs `cover: none`.

## Non-functional requirements
- **NFR-1**: Reading tags of one file takes under 100 ms for files with 300×300 covers; cover decode of a 1000×1000 JPEG under 600 ms.

## Edge cases & error handling
- Corrupt tag block: tag read returns what it parsed, `tags: warn corrupt`, no crash.
- Cover file over 8 MB, or larger than the pixel limits in FR-3, or not enough free PSRAM: skipped with `cover: too large`.

## Out of scope
- Library indexing (018)
- UI drawing of covers (023)

## Affected areas
- `firmware/aka_walkman/components/aka_tags/`: new component
- `firmware/aka_walkman/tools/dither_ref.py`: reference dither

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_tags`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 003 (SD mount)
- 008 (decoder framework)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Thumbnail size 32×32; Floyd-Steinberg with serpentine scan
