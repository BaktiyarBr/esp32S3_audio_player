# SD test fixture pack

Known audio, tag, playlist and damaged files that the hardware checks refer to.
The files are generated on your machine and are not committed (`sd/` here is
gitignored). Needs `ffmpeg`, `ffprobe`, `flac` and `lame`; `wavpack` and `mac`
(Monkey's Audio) are optional.

## Make the pack

From `firmware/aka_walkman/`:

```sh
python3 tools/make_fixtures.py --out tests/fixtures/sd
python3 tools/verify_fixtures.py tests/fixtures/sd
```

It takes well under a minute and about 100 MB. The folder must be empty, or
pass `--force` to write into it anyway. Without `mac` the run prints
`MISSING: test/ape_44100_16.ape`; this is expected.

## Copy it to the card

Format the card FAT32 or exFAT, mount it, and copy the *contents* of `sd/` to
the top of the card:

```sh
cp -r tests/fixtures/sd/. /run/media/$USER/<card>/
sync
python3 tools/verify_fixtures.py /run/media/$USER/<card>
```

The card then has `/test.flac`, `/test.lrc`, `/Podcasts/test.flac`,
`/test/...`, `/tag_cover_ref.jpg` and `/manifest.json`, which the firmware sees
under `/sdcard/`.

## Library-size tests

```sh
python3 tools/make_fixtures.py --library 500 --out /tmp/lib
cp -r /tmp/lib/lib /run/media/$USER/<card>/
```

`N` is 1 to 20000. The tracks are 1 s each, 20 artists and 40 albums, under
`lib/000/`, `lib/001/`, ... with 100 files per folder. Use a fresh `--out`
folder when you change `N`: `--force` overwrites files but never deletes them.

## Reading the manifest

```sh
python3 tools/manifest_get.py tests/fixtures/sd/manifest.json test/flac_96000_24.flac pcm_crc32_s32
python3 tools/manifest_get.py tests/fixtures/sd/manifest.json - gapless_ab_pcm_crc32_s32
```

- `pcm_crc32_s32`: CRC-32 (8 hex digits) of the decoded stream as interleaved
  little-endian 32-bit samples, left-aligned.
- `rms_dbfs`: left and right level of a lossy file as decoded by ffmpeg, in dB
  relative to full scale.
- DSD files: `sample_rate` and `frames` count 1-bit samples. Their CRC is of
  ffmpeg's PCM conversion, so it cannot be compared with a DoP stream.
