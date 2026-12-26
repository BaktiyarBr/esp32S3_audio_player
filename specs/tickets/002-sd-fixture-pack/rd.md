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
- **FR-1**: `tools/make_fixtures.py --out <dir>` writes the pack under `<dir>` using `ffmpeg`, `flac`, `lame` and `wavpack` from this machine. It always writes `<dir>/test.flac` (44.1 kHz, 16-bit, stereo, 120 s: left 1 kHz sine, right 1.5 kHz sine, -6 dBFS), a byte-identical copy `<dir>/Podcasts/test.flac`, and `<dir>/test.lrc` with one line every 2 s (`[00:00.00]Line 0`, `[00:02.00]Line 1`, ... `[01:58.00]Line 59`).
- **FR-2**: Under `<dir>/test/` it writes: `wav_44100_16.wav`, `wav_96000_24.wav`, `wav_192000_24.wav`, `aiff_44100_16.aiff`, `flac_44100_16.flac`, `flac_96000_24.flac`, `flac_192000_24.flac`, `mp3_44100.mp3` (128 kbit/s CBR), `aac_44100.m4a`, `alac_96000_24.m4a`, `vorbis_44100.ogg`, `opus_48000.opus`, `wma_44100.wma`, `mka_flac.mka`, each 10 s with the same two-tone signal.
- **FR-3**: It also writes `dsd64.dsf`, `dsd64.dff` and `dsd128.dsf` (10 s, 1 kHz tone, written by the script's own DSF/DFF writer), `flac_192000_24_long.flac` (70 s), `wv_44100_16.wv` (from `wavpack`), `autoeq_sample.txt` (AutoEq `ParametricEQ.txt` format, preamp -6.0 dB, 10 `PK` filters) and, only if an APE encoder (`mac`) exists on the machine, `ape_44100_16.ape`. A file that cannot be made is listed under `missing` in the manifest.
- **FR-4**: Gapless set: `gapless_a.flac`, `gapless_b.flac` (one continuous 1 kHz sine split at sample 441000, 44.1 kHz/16-bit) and `gapless_c_48k.flac` (48 kHz). Tag set: `tag_id3.mp3`, `tag_vorbis.flac`, `tag_mp4.m4a`, each with title `Test Title`, artist `Test Artist`, album `Test Album`, track `3/9`, and a 300×300 JPEG cover (also saved as `tag_cover_ref.jpg`). `tag_vorbis.flac` is 120 s long, the other two 10 s. Playlist set: `list.m3u8`, `list.pls`, `album.cue` + `album.flac` (3 tracks).
- **FR-5**: Edge set: `corrupt_truncated.flac` (cut at 40 %), `empty.mp3` (0 bytes), `名前_ünï_ñ.flac` (Unicode name), and `long_<x repeated>.flac` whose full name is exactly 255 bytes (the file system limit).
- **FR-6**: `manifest.json` lists, for every file: name, format, sample rate, bit depth, channels, frame count, duration, and for lossless files `pcm_crc32_s32` (CRC-32 of the decoded stream as little-endian signed 32-bit samples, left-aligned) and for lossy files per-channel `rms_dbfs` (decoded by ffmpeg). Tag files list expected tags. The manifest also has `gapless_ab_pcm_crc32_s32`: the CRC-32 of `gapless_a` decoded followed by `gapless_b` decoded. `tools/manifest_get.py <manifest.json> <relative file> <field>` prints one field of one entry (used by hardware checks); with `-` as the file it prints a top-level field.
- **FR-7**: `tools/make_fixtures.py --library <N> --out <dir>` writes N short tracks (1 s each) with 20 different artists, 40 albums and varied genres under `<dir>/lib/` for library-size tests (N up to 20000, tags only differ, audio is shared by hard link or copy).
- **FR-8**: `tools/verify_fixtures.py <dir>` re-reads the pack with `ffprobe` and checks every manifest entry; exits 0 only if all match. Running the generator twice gives byte-identical files and manifest (fixed seeds, no timestamps).

## Non-functional requirements
- **NFR-1**: Generation of the full pack finishes in under 5 minutes.

## Edge cases & error handling
- An optional encoder (`mac`, `wavpack`) is missing: that file goes under `missing`, the run exits 0 and prints `MISSING: <file>`. A required tool (`ffmpeg`, `flac`, `lame`) is missing: prints `error: <tool> not found`, writes nothing and exits 3.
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
- None (host-only; `firmware/aka_walkman/tools/` is created if it does not exist yet)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`; A ticket generates the SD fixture pack; the user copies it to the card
- **Decided by the ticket writer**: DSF/DFF come from a custom writer; no APE encoder is installed here, so APE is normally listed as missing and the user may supply a real file later; Fixture pack lives in `tests/fixtures/sd/` and is gitignored (large)
