# 020: Nokia 5110 LCD driver: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Text on screen (covers FR-2, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "lcd clear" "lcd text 0 0 HELLO" "lcd dump"`
- **Expected**: in the dump, the first 8 rows contain `#` pixels in columns 0..29 and nothing beyond column 35; 48 lines of 84 characters.

### E-2: Golden test pattern (covers FR-1, FR-2)
- **Type**: automated
- **Steps**:
  1. Host test renders text `Ab1` with both fonts, a rect, a line and a bitmap into a fake framebuffer and compares with `tests/golden/lcd_primitives.txt`
- **Expected**: output equals the golden file character for character.

### E-3: Clipping (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host test: text at x=80, rect at x=-5, bitmap beyond the bottom
- **Expected**: no write outside the 504-byte buffer (checked with guard bytes).

### E-4: Dirty rectangle (covers FR-3, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "lcd test" "lcd flush" "lcd flush"`
- **Expected**: first flush logs `lcd: flush bytes=<n> ms=<t>` with t at most 5; second logs `bytes=0`.

### E-5: Backlight and contrast (covers FR-1, FR-4)
- **Type**: human
- **Steps**:
  1. Run `lcd bl 0`, `lcd bl 100`, `lcd contrast 40`, `lcd contrast 70`
- **Expected**: backlight dims and brightens smoothly without flicker; contrast changes the dark level; text stays readable at some contrast value.

### E-6: Dump format (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "lcd dump" | sed -n '/dump begin/,/dump end/p' | awk 'length($0)==84' | wc -l`
- **Expected**: prints 48.

### E-7: Non-blocking (covers FR-6)
- **Type**: automated
- **Steps**:
  1. Host test with a fake SPI that delays 3 ms: flush from a task
- **Expected**: flush returns after the SPI transfer and takes no other lock.

## Edge case checks

### E-8: SPI error (covers edge:spi)
- **Type**: automated
- **Steps**:
  1. Host test: fake SPI returns an error 5 times in 1 s
- **Expected**: at most one `lcd: spi error` line per second.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-2, E-5 |
| FR-2 | E-1, E-2, E-3 |
| FR-3 | E-4 |
| FR-4 | E-5 |
| FR-5 | E-1, E-6 |
| FR-6 | E-7 |
| NFR-1 | E-4 |
| edge:spi | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
