# 047: Scrobbling to Last.fm and ListenBrainz

**Status:** ready

## Summary
Record what was played and submit it to Last.fm or ListenBrainz when Wi-Fi is available, queueing submissions offline.

## Why
Listed listening feature.

## User stories
- As a listener, I want my plays recorded on my account.

## Functional requirements
- **FR-1**: A scrobble is recorded when a track longer than 30 s has played for at least half of its length or 4 minutes, whichever is first; the entry (artist, title, album, duration, UTC start time) is appended to `/sdcard/.aka/scrobble.queue` (JSON lines) immediately, even with no network.
- **FR-2**: When Wi-Fi is up, and also every 30 minutes in local mode if the queue is not empty and a service is configured (through `aka_wifi_acquire`, ticket 036), or on `scrobble flush`, the queue is submitted in batches of at most 50 to ListenBrainz (`/1/submit-listens`, token in setting `lb_token`) and/or Last.fm (`track.scrobble`, session key in `lastfm_session`, API key and secret in `lastfm_key` and `lastfm_secret`, MD5 signature); accepted entries are removed from the file; failures keep them with a back-off of 1, 5, 30 minutes.
- **FR-3**: All tokens are SECRET settings (ticket 025), set on the console or in the web UI when ticket 037 is present; the user obtains the Last.fm session key with `tools/lastfm_auth.py` on a computer; secrets never appear in logs (`scrobble: submit n=<k> service=<lb|lastfm> ok=1`).
- **FR-4**: Skipped tracks (less than the rule) and paused time are not scrobbled; a track replayed after finishing counts again; a 'now playing' update is sent when a track starts and Wi-Fi is up.
- **FR-5**: The queue file keeps at most 5000 entries; the oldest are dropped with `scrobble: queue full`.

## Non-functional requirements
- **NFR-1**: Recording an entry takes under 20 ms and never blocks audio.

## Edge cases & error handling
- Clock not synced (no NTP yet): entries are stamped later when time becomes valid or marked `time_unknown` and submitted with the sync time minus the played duration.
- Server 4xx other than rate limit: entry dropped with `scrobble: rejected`.

## Out of scope
- Love/like buttons
- Libre.fm and other services

## Affected areas
- `firmware/aka_walkman/components/aka_scrobble/`: new component
- `firmware/aka_walkman/tools/lastfm_auth.py`: helper that obtains a session key
- `firmware/aka_walkman/tools/fake_scrobble_server.py`: local test server

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_scrobble`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 015 (player and session interface)
- 025 (settings registry)
- 036 (Wi-Fi)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Test server speaks both APIs over plain HTTP via a setting `scrobble_base_url` used only in tests; `scrobble_test_fast=1` (tests only) lowers the thresholds to 5 s
