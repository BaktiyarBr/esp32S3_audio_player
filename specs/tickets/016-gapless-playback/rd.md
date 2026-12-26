# 016: Gapless playback

**Status:** ready

## Summary
Make consecutive tracks join without a gap: pre-open the next decoder, trim encoder delay and padding, and keep the output continuous when sample rates match; when they differ, switch with the shortest click-free gap.

## Why
Albums that flow into each other (live, classical, DJ mixes) are broken by gaps.

## User stories
- As a listener, I want albums to play without gaps, so that mixes and live albums sound as intended.

## Functional requirements
- **FR-1**: `aka_player` opens the next queue entry's decoder at least 3 s before the current one ends and starts feeding it with no silence between the last frame of one track and the first frame of the next when sample rate and bit depth match.
- **FR-2**: Encoder delay and padding from MP3 (LAME tag, ticket 010) and MP4 (edit list, ticket 011) are trimmed from track start and end; FLAC/WAV need no trimming.
- **FR-3**: When the rate or bit depth differs, the transition uses the engine's mute-reconfigure-unmute sequence and logs `play: gap_ms=<n>` with n at most 150.
- **FR-4**: A debug tap (`CONFIG_AKA_AUDIO_TAP`, default n) lets the audio engine log a CRC-32 of all frames pushed since the first `play` as `audio: tap_crc32=<hex> frames=<n>`.
- **FR-5**: Gapless can be turned off (`gapless on|off`, default on); with it off, tracks start after a normal start sequence.

## Non-functional requirements
- **NFR-1**: Gap between same-rate tracks is 0 samples.
- **NFR-2**: Pre-opening a decoder does not cause underruns.

## Edge cases & error handling
- Next entry fails to open: current track ends normally, error logged, playback moves on.
- User skips during pre-open: pre-opened decoder is closed cleanly with no leak.

## Out of scope
- Crossfade
- Gapless between network streams

## Affected areas
- `firmware/aka_walkman/components/aka_player/`: extend: pre-open, trimming, gap logging
- `firmware/aka_walkman/components/aka_audio/`: only the tap

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- firmware/aka_walkman/components/aka_codec*: other tickets

## Dependencies
- 015, 010, 011

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Pre-open lead time 3 s; Maximum different-rate gap 150 ms
