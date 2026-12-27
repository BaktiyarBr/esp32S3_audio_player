# 027-power-saving-policy results

A-1 | PASS | specs/tickets/027-power-saving-policy/evidence/A-1.log (effe74d: build exit 0, no compiler warnings)
A-2 | PASS | specs/tickets/027-power-saving-policy/evidence/A-2.log (effe74d: 120/120 host tests)
E-1 | PASS | specs/tickets/027-power-saving-policy/evidence/E-1.log (active, dim, display_off, idle_sleep, `cs43131: power down`, light sleep)
E-2 | PASS | specs/tickets/027-power-saving-policy/evidence/E-2.log (`cpu_mhz=160` at 44.1/16, `cpu_mhz=240` at 192/24, `underruns=0`)
E-3 | HUMAN | wake by MX1 and by the encoder, no pop, volume unchanged: left to the user
E-4 | PASS | specs/tickets/027-power-saving-policy/evidence/E-4.log (dry-run build: `power: shutdown sequence done (dry)` 60.4 s after pause)
E-5 | PASS | specs/tickets/027-power-saving-policy/evidence/E-5.log
E-6 | PASS | specs/tickets/027-power-saving-policy/evidence/E-6.log (`pm: state=active cpu_mhz=`, lock counts)
E-7 | PASS | specs/tickets/027-power-saving-policy/evidence/E-7.log
R-1 | PASS | specs/tickets/027-power-saving-policy/evidence/A-2.log
R-2 | PASS | specs/tickets/027-power-saving-policy/evidence/R-2.log (`boot ok`, no panic line)

## How the board checks ran

Board checks ran on commit effe74d: E-4 on a build with `CONFIG_AKA_PM_DRYRUN=y`,
the rest on a normal build. The boards report `effe74d-dirty` because evidence
logs were uncommitted at build time; no source differed. Only `otadata` and the
app (ota_0) were written, with esptool, so `hwlog.sh` ran without `-f`. The
volume was at most 20 (-46.7 dB). E-1 and E-2 have `vol 20` and `eq_on 0` in
front; the user's equaliser is flat, which counts as inactive anyway.

## Further board checks (not in eval.md)

| Log | Shows |
|-----|-------|
| X-sleep | 397 light sleeps in 5 min, two wakes over serial, same free internal RAM before and after, no watchdog, `pm` task stack 2440 of 4096 bytes never used |
| X-pcm | pause, DAC off, sleep, resume: playing again, volume (0x90001) and gain (0x80000) unchanged, no underrun |
| X-dsd128, X-dsd64 | the same for DSD: DoP register 0x70004 is 0x54 / 0x50 again, volume unchanged, `underruns=0` |
| X-ram | free internal RAM and underruns, below |
| 00-before | on 030's build, a console line after 35 s of quiet is still answered (hwlog.py change) |

The DSD checks first reported 3 FAIL: the script read 0x70002 (DSD mute and
filter) where the DoP setting is in 0x70004, and asked for the DSD volume
registers, which `dac regs` does not print. The same logs were checked again
against the right registers; the driver writes PCM and DSD volume together.

## Free internal RAM on the board

| State | Bytes free | Largest block | main with 035 |
|-------|-----------|---------------|---------------|
| Idle after stop | 163819 | 57344 | 171071 |
| Playing a 44.1 kHz FLAC | 99735 | 34816 | 106991 |
| Playing DSD128 | 106935 | 38912 | not measured |

The last column is ticket 035's measurement, not a run of this turn. A start that
resumes a paused track has 130923 bytes free until the track is stopped.

## Found on the board and fixed

- While asleep, `input: ladder N read rc=ESP_ERR_TIMEOUT` many times a second:
  the power task and the input task read the key ADC at once (0fa0e93).
- Always: `lib: query=stats` five times a second, from the power task asking the
  library whether it is scanning (effe74d).

Neither made a check of eval.md fail.

## Known, not changed

- While the player sleeps, `ui: slow draw ms=1020` appears about once a second
  (E-1, X-sleep): the chip sleeps in the middle of a draw. The display is off
  then. Quietening it needs `aka_ui`, outside this ticket.
- On USB power the light and display can come back by themselves: `aka_power`
  infers "charging" from the gauge, and each such change counts as plugging in.
- Not tried on the board: that a firmware update or a library scan keeps the
  player awake (host tests do not cover the power task either).

## Left on the board

The normal build of effe74d on ota_0, `autooff=0`. The settings recorded before
the first flash are back (evidence/restore-final.log); new are `boot_mode=local`
and `last_mode=local` (ticket 035), and the three Bluetooth settings of 030's
build are not listed by this image; their stored values were not touched. NVS,
bootloader, partition table and recovery were not written by esptool.

Exception to Affected areas: `firmware/aka_walkman/tools/hwlog.py`, shared by all tickets, was changed (allowed by the coordinator). Reason: a paused player goes into light sleep and loses the first bytes sent to it, which would eat commands in everyone's tests. A console line that follows 30 s or more of quiet is now led by two empty lines, sent before the line is due, so its time does not change. Options, exit codes and messages are unchanged; the console answers an empty line with its prompt only (host test `test_empty_line_prints_nothing`).
