# 002: SD test fixture pack generator: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Pack generated (covers FR-1, FR-2, FR-3)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd`
  2. `ls $TMPDIR/sd/test.flac $TMPDIR/sd/test | wc -l`
- **Expected**: exit 0; every file named in FR-1..FR-3 exists in `$TMPDIR/sd/test/` (test.flac in the root); at most `wv_*` and `ape_*` are absent and appear under `missing` in the manifest.

### E-2: Gapless, tag, playlist, edge sets (covers FR-4, FR-5)
- **Type**: CLI
- **Steps**:
  1. `ls $TMPDIR/sd/test | grep -E 'gapless_|tag_|list\.|album\.' | wc -l`
  2. `ls $TMPDIR/sd/test | grep -c -E 'corrupt_truncated|empty|ünï|long_'`
  3. `ffprobe -v error -show_entries format_tags=title,artist,album $TMPDIR/sd/test/tag_vorbis.flac`
- **Expected**: first count is 10 (gapless_a, gapless_b, gapless_c_48k, tag_id3, tag_vorbis, tag_mp4, list.m3u8, list.pls, album.cue, album.flac); second prints 4; ffprobe shows `Test Title`, `Test Artist`, `Test Album`.

### E-3: Manifest complete (covers FR-6)
- **Type**: automated
- **Steps**:
  1. `python3 -c "import json;m=json.load(open('$TMPDIR/sd/manifest.json'));print(len(m['files']));print(all('pcm_crc32_s32' in f for f in m['files'] if f['lossless']));print(all('rms_dbfs' in f for f in m['files'] if not f['lossless'] and f['kind']=='audio'))"`
- **Expected**: first line equals the number of generated files; next two lines print `True`.

### E-4: Library mode (covers FR-7)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --library 500 --out $TMPDIR/lib`
  2. `find $TMPDIR/lib/lib -type f | wc -l`
- **Expected**: count is 500; tags of the files contain at least 20 distinct artists (`ffprobe` on a sample of 50).

### E-5: Verify and determinism (covers FR-8, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/verify_fixtures.py $TMPDIR/sd; echo rc=$?`
  2. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd2 && diff -r $TMPDIR/sd $TMPDIR/sd2 && echo SAME`
  3. `time` the generator run
- **Expected**: verify prints `rc=0`; diff prints nothing then `SAME`; generation time under 5 minutes.

## Edge case checks

### E-6: Missing encoder and non-empty dir (covers edge:missing)
- **Type**: CLI
- **Steps**:
  1. `PATH=/usr/bin/nonexistent python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd3; echo rc=$?` (with ffmpeg hidden)
  2. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd; echo rc=$?`
- **Expected**: first run prints `MISSING:` lines or a clear error about ffmpeg and exits non-zero without a stack trace; second exits 2 saying the directory is not empty.

## Regression checks
- Host tests still pass (same command as above)

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-1 |
| FR-3 | E-1 |
| FR-4 | E-2 |
| FR-5 | E-2 |
| FR-6 | E-3 |
| FR-7 | E-4 |
| FR-8 | E-5 |
| NFR-1 | E-5 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-6 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
