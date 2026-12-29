# 053: Hidden animation behind the Konami code: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and `/sdcard/test.flac` on the card. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree, without a `local/` animation, so that the board shows the bouncing ball: `cd firmware/aka_walkman && idf.py build`.

`<code>` below stands for these commands, in order:
`"ui key enc rot 1" "ui key enc rot 1" "ui key enc rot -1" "ui key enc rot -1" "ui key mx2 press" "ui key mx3 press" "ui key mx2 press" "ui key mx3 press" "ui key mx1 press" "ui key enc push"`

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*` and `components/screens/`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including `test_konami` and `test_animation`

## Acceptance checks

### E-1: The sequence (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host tests `aka_screen_settings.test_konami` and `aka_screen_settings.test_menu`
- **Expected**: both knob directions open it; wrong, short and reordered sequences do not; an extra notch is forgiven; a mistake starts over.

### E-2: Opens on the board (covers FR-1, FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "ui show settings_about" <code> "lcd dump"`
- **Expected**: the log shows `screen=animation`; row 46 of the dump (y = 45) is 84 `#` (the floor) and a filled ball is above it.

### E-3: Moves and loops (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host test `aka_screen_animation.test_animation`
- **Expected**: the first frame matches the golden picture; the picture differs half a loop later and is the same again after a whole one.

### E-4: Leaving (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "ui show settings_about" <code> "ui key mx1 press" "lcd dump"`
  2. The same with `"ui key mx4 press" "ui key mx4 release"` in place of `"ui key mx1 press"`
- **Expected**: both times the log shows `screen=settings_about` after `screen=animation`, and the dump shows the About screen.

### E-5: Your own GIF (covers FR-4, FR-5)
- **Type**: CLI
- **Steps**:
  1. Make a small test GIF with Pillow in `$TMPDIR`, of 5 frames of 200 ms. Convert it into `local/animation.1bpp`, run `idf.py reconfigure build`
  2. `git status --short`
  3. Delete that `local/` folder, run `idf.py reconfigure build`
- **Expected**: the converter prints `10 frames, 5280 bytes`. In `build/aka_walkman.map` the symbols `_binary_animation_1bpp_start` and `_end` are 5280 bytes apart after step 1 and 10560 after step 3. Git shows nothing under `local/`.

### E-6: Left out of the build (covers FR-7)
- **Type**: CLI
- **Steps**:
  1. Build in a separate build folder with its own `sdkconfig` and `CONFIG_AKA_HIDDEN_ANIMATION=n`
- **Expected**: the build exits 0 and its map file has no `_binary_animation_1bpp_start`.

### E-7: No third-party frames (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `git log --name-only --format= main..HEAD | sort -u`
- **Expected**: no GIF and nothing under `local/`; the only `.1bpp` file is `aka_screen_animation/animation.1bpp`, and it is byte for byte what `tools/make_default.py` writes.

### E-8: README (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. Read the new section of `README.md`
- **Expected**: it has the convert, reconfigure and build commands, names Bad Apple as an example, and does not give the key sequence away.

### E-9: Audio keeps playing (covers the non-functional requirement)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "play /sdcard/test.flac" "ui show animation" "@wait 30" "audio"`
- **Expected**: `underruns=0`.

### E-10: On the real screen (covers FR-1, FR-2)
- **Type**: human
- **Steps**:
  1. Build with an animation of your own in `local/` and flash. Enter the sequence with the real knob and keys
- **Expected**: it opens without much practice, the picture is easy to recognise and the motion does not smear too much.

## Regression checks
- Host tests still pass (same command as above)
