# 002: SD test fixture pack generator

**Status:** ready

## Summary
A host-only tool that generates a deterministic set of audio, tag, playlist and corrupt files plus a `manifest.json`, to be copied onto the board's SD card. All later hardware checks refer to these files.

## Why
Workers cannot hear audio or bring their own music. Known test files with known sample counts, CRCs and levels make decoder and playback checks objective.

## User stories
- As a worker, I want known audio files with expected values, so that decoder checks are exact.
- As the user, I want to copy one folder to an SD card, so that every hardware check has its input.

## Functional requirements
- **FR-1**: `tools/make_fixtures.py --out <dir>` writes the pack under `<dir>` using `ffmpeg`/`flac`/`lame` on this machine. It always writes `<dir>/test.flac` (44.1 kHz, 16-bit, stereo, 10 s: left 1 kHz sine, right 1.5 kHz sine, -6 dBFS).
- **FR-2**: Under `<dir>/test/` it writes: `wav_44100_16.wav`, `wav_96000_24.wav`, `wav_192000_24.wav`, `aiff_44100_16.aiff`, `flac_44100_16.flac`, `flac_96000_24.flac`, `flac_192000_24.flac`, `mp3_44100.mp3` (128 kbit/s CBR), `aac_44100.m4a`, `alac_96000_24.m4a`, `vorbis_44100.ogg`, `opus_48000.opus`, `wma_44100.wma`, `mka_flac.mka`, each 10 s with the same two-tone signal.
- **FR-3**: It also writes `dsd64.dsf` and `dsd64.dff` (DSD64, 10 s, 1 kHz tone, written by the script's own DSF/DFF writer), and, only if an encoder exists on the machine, `wv_44100_16.wv` and `ape_44100_16.ape`. Files that cannot be made are listed under `missing` in the manifest instead.
- **FR-4**: Gapless set: `gapless_a.flac`, `gapless_b.flac` (one continuous 1 kHz sine split at sample 441000, 44.1 kHz/16-bit) and `gapless_c_48k.flac` (48 kHz). Tag set: `tag_id3.mp3`, `tag_vorbis.flac`, `tag_mp4.m4a`, each with title `Test Title`, artist `Test Artist`, album `Test Album`, track `3/9`, and a 300×300 JPEG cover. Playlist set: `list.m3u8`, `list.pls`, `album.cue` + `album.flac` (3 tracks).
- **FR-5**: Edge set: `corrupt_truncated.flac` (cut at 40 %), `empty.mp3` (0 bytes), `名前_ünï_ñ.flac` (Unicode name), and a 300-character-long file name `long_...flac`.
- **FR-6**: `manifest.json` lists, for every file: name, format, sample rate, bit depth, channels, frame count, duration, and for lossless files `pcm_crc32_s32` (CRC-32 of the decoded stream as little-endian signed 32-bit samples, left-aligned) and for lossy files per-channel `rms_dbfs` (decoded by ffmpeg). Tag files list expected tags. The manifest also has `gapless_ab_pcm_crc32_s32`: the CRC-32 of `gapless_a` decoded followed by `gapless_b` decoded. `tools/manifest_get.py <manifest.json> <relative file> <field>` prints one field of one entry (used by hardware checks).
- **FR-7**: `tools/make_fixtures.py --library <N> --out <dir>` writes N short tracks (1 s each) with 20 different artists, 40 albums and varied genres under `<dir>/lib/` for library-size tests (N up to 20000, tags only differ, audio is shared by hard link or copy).
- **FR-8**: `tools/verify_fixtures.py <dir>` re-reads the pack with `ffprobe` and checks every manifest entry; exits 0 only if all match. Running the generator twice gives byte-identical files and manifest (fixed seeds, no timestamps).

## Non-functional requirements
- **NFR-1**: Generation of the 1 000 000-sample pack finishes in under 5 minutes.

## Edge cases & error handling
- An encoder is missing: that file goes under `missing`, the run still exits 0 and prints `MISSING: <file>`.
- `--out` directory not empty: tool refuses and exits 2 unless `--force`.

## Out of scope
- Copying files to the SD card (the user does it)
- Any firmware code

## Affected areas
- `firmware/aka_walkman/tools/make_fixtures.py`: generator
- `firmware/aka_walkman/tools/verify_fixtures.py`: verifier
- `firmware/aka_walkman/tests/fixtures/README.md`: how to copy to the card; generated files are not committed
- `.gitignore`: ignore generated `firmware/aka_walkman/tests/fixtures/sd/`

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- `firmware/aka_walkman/main/`, `firmware/aka_walkman/components/`

## Dependencies
- None (host-only; can start before 001 finishes if `firmware/aka_walkman/tools/` is created by this ticket)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`; A ticket generates the SD fixture pack; the user copies it to the card
- **Decided by the ticket writer**: WavPack, APE and DSF cannot be produced by ffmpeg here: DSF/DFF come from a custom writer, WavPack/APE are produced only if an encoder exists, else listed as missing and the user may supply real files later; Fixture pack lives in `tests/fixtures/sd/` and is gitignored (large)
