# 015: Playback engine: queue, transport, playlists

**Status:** ready

## Summary
Component `aka_player` connects decoders to the audio engine: play, pause, stop, next, previous, seek, queue, shuffle, repeat, and loading of M3U/M3U8, PLS and CUE playlists.

## Why
This is the heart of local playback; the UI and every network source drive it.

## User stories
- As a listener, I want to play, pause, skip and seek, so that I control my music.
- As a listener, I want playlists and albums with CUE sheets to work.

## Functional requirements
- **FR-1**: `aka_player` runs a decode task on core 1 that opens the track through `aka_codec`, reconfigures `aka_audio` when the track's rate or bit depth differs, and pushes PCM; mono tracks are expanded to stereo.
- **FR-2**: Transport API and console commands: `play <path>` (log `play: start file=<path> rate=<n> bits=<n>`), `pause`, `resume`, `stop`, `next`, `prev` (restarts the track if more than 3 s in, else previous), `seek <ms>` (logs `play: seek ms=<n>`). While playing it logs `play: pos_ms=<n> underruns=<n>` every 10 s, and `play: end file=<path>` at the end of a track.
- **FR-3**: Queue: `queue add <path>`, `queue clear`, `queue list` (`queue: <index> <path>`), `queue remove <index>`; at the end of a track the next entry starts automatically; at the end of the queue it logs `play: queue end`. `play-queue` starts playing the queue from its first entry.
- **FR-4**: `shuffle on|off` (Fisher-Yates with a seed logged as `play: shuffle seed=<n>`, every track once before repeating) and `repeat off|one|all`.
- **FR-5**: Playlists: `playlist load <path>` appends M3U/M3U8 (relative or absolute paths, `#EXTINF` ignored for ordering, UTF-8) and PLS entries; for CUE sheets each `TRACK` becomes a queue entry `<file>#<n>` that starts at its `INDEX 01` offset and ends at the next one.
- **FR-6**: Player events (`AKA_EVENT_PLAY_STARTED`, `_PAUSED`, `_STOPPED`, `_TRACK_CHANGED`, `_ERROR`) carry the queue index and are posted on the default event loop; a shutdown handler (`AKA_SHUTDOWN`, priority 90) pauses with a fade-out.
- **FR-7**: Sessions: the component provides the one shared now-playing interface. A source registers `aka_session_ops_t` (`play_pause`, `next`, `prev`, `seek`, `set_volume`; unsupported ones are NULL) and publishes `aka_session_info_t` (source name, title, artist, album, format text, duration, position, state, optional 128-byte 1-bit cover). The local player is the default session; `aka_session_activate()` switches it, each change posts `AKA_EVENT_SESSION_CHANGED`, and `aka_session_cmd()` sends key commands to the active session. Console `session` prints `session: src=<s> title=<t> state=<playing|paused|stopped> pos_ms=<n>`.
- **FR-8**: `aka_player_play_src(aka_src_t *, hint, const aka_session_info_t *)` plays a byte source from another component (network streams) through the same decode path.
- **FR-9**: `aka_player_set_transform(fn, ctx)` runs one optional function on decoded PCM before it enters the ring buffer and may change the number of frames (used for playback speed, ticket 048).
- **FR-10**: The queue can be reordered and read through an API (`aka_queue_get`, `_insert_next`, `_append`, `_remove`, `_clear`).

## Non-functional requirements
- **NFR-1**: Zero underruns playing a 192 kHz/24-bit FLAC for 60 s while the console is used.
- **NFR-2**: Skipping to the next track starts audio within 300 ms.

## Edge cases & error handling
- A track fails to decode: log `play: error file=<path>`, skip to the next entry; five failures in a row stop playback with `play: giving up`.
- Playlist entry missing: logged and skipped.
- `seek` beyond the end: goes to the end and moves on to the next track.

## Out of scope
- Gapless joins (ticket 016)
- Tags and cover art (017)
- UI (022+)

## Affected areas
- `firmware/aka_walkman/components/aka_player/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_player`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 003 (SD mount)
- 005 (DAC driver)
- 006 (audio engine and its hooks)
- 007 (power key and fuel gauge)
- 008 (decoder framework)
- 009 (FLAC)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: `prev` threshold is 3 s; CUE entries use the `file#n` convention internally
