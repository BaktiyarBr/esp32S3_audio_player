# 051-headphone-profiles results

A-1 | PASS | specs/tickets/051-headphone-profiles/evidence/A-1.log
A-2 | PASS | specs/tickets/051-headphone-profiles/evidence/A-2.log
E-1 | PASS | specs/tickets/051-headphone-profiles/evidence/E-1.log
E-2 | HUMAN | left to the user: measurement with low-impedance earphones and 250 ohm headphones on the board
E-3 | HUMAN | left to the user: unplug and plug while music plays
E-4 | PASS | specs/tickets/051-headphone-profiles/evidence/E-4.log
E-5 | PASS | specs/tickets/051-headphone-profiles/evidence/E-5.log
E-6 | PASS | specs/tickets/051-headphone-profiles/evidence/E-6.log
E-8 | PASS | specs/tickets/051-headphone-profiles/evidence/E-8.log
E-9 | PASS | specs/tickets/051-headphone-profiles/evidence/E-9.log
E-7 | PASS | specs/tickets/051-headphone-profiles/evidence/E-7.log
R-1 | PASS | specs/tickets/051-headphone-profiles/evidence/R-1.log
R-2 | PASS | specs/tickets/051-headphone-profiles/evidence/R-2.log

## For a later clean-up: linker wraps in aka_headphones

The headphones component reaches into other components with `--wrap` (listed in its CMakeLists.txt). A later ticket should replace them with hooks those components offer.

- aka_hp_wraps.c: `aka_audio_set_process` (profile preamp ahead of the equaliser), `aka_player_pause` (a pause by the user is not undone)
- aka_hp_dsd.c: `cs43131_write_list` (preamp on DSD, and the level gate on register lists)
- aka_hp_gate.c: `cs43131_write` (the level gate on single registers)
- aka_hp_standby.c also wraps `aka_cs43131_port_set_reset` (counts the DAC's power-ups)
- aka_hp_standby.c, wake from power saving: `aka_pm_dac_down`, `aka_pm_dac_up`, `aka_cs43131_power_down`

aka_hp_standby.c, aka_hp_dsd.c and aka_hp_port_idf.c also include private headers of aka_cs43131, aka_hp_standby.c one of aka_pm and aka_hp_task.c one of aka_settings.

The three wake wraps still fit the branch fix-ble-light-sleep (1bbf7f3): it changes neither the functions nor the places that call them from another file.

With headphones in, the 1.8 V rail stays on while the DAC is idle (about 0.6 mW, estimated, not measured).

A command that keeps the headphones task busy for more than 0.6 s while the DAC is on, other than `hp measure` (for example `Import profiles`), makes the next wake from power saving measure again and start at the safe volume, although the headphones are the same.

## Left open after the review of the level gate (cd37fec), not fixed

The gate itself had no way round it. Read from the code, not reproduced:

- Loud, very narrow, in the proof of "same plug": headphones unplugged and others plugged in during the last 0.9 s before the standby starts are taken for the same ones, because the standby discards the DAC's unplug flag (aka_hp_standby.c).
- Loud, needs a failing I2C write: if the volume cannot be lowered for new headphones, the gain asked for is still noted as given, and a later wake with the same plug restores the old volume (aka_hp_logic.c).
- Fixed since: an audio restart after a fault, or a quick `dac off` and `dac on`, left the level at gain low and -30 dB. The task now counts power-ups and measures the plug again.
- As before the gate: a plug measured again after `dac off` or a fault keeps its volume if the impedance agrees, so headphones of the same impedance swapped while the DAC was off pass as the same. Since 918385c this also covers an audio restart or a quick `dac off` and `dac on`: such headphones get the old volume back instead of staying at -30 dB.
- Under a wake that was given up on, a profile change can remove preamp attenuation from running sound; it stays under the gate.
- While the gate holds, `hp status` and the menu report the gain asked for, not the low gain on the chip.
- An audio restart during playback now pauses it for a few seconds while the headphones are measured again.
- No audible effect (review of 918385c): a DAC powered up and off again between two polls no longer gets gain `low` noted for the next stream. The gate still holds the level at that power-up.

## Board checks of the wake fix

Run on the board with images built from 918385c (the last code commit of the fix), no headphones plugged in, volume 20 (-46.7 dB). The `standby` image has the detect polarity flipped, so the empty jack reads as plugged and the standby path runs. It is a test image and is no longer on the board.

| Image and path | Pause | DAC's first wake line to sound | Order in the log (times from that line) |
|---|---|---|---|
| standby: same plug, DAC in standby | 45 s | 62 ms | gain `low` (same headphones) at 21 ms, format, unmute at `low` and the old volume at 62 ms, play at 64 ms |
| standby: same plug, chip in light sleep | 110 s | 62 ms | the same |
| normal: empty jack, supply off | 45 s | 313 ms | `no headphones` at 272 ms, format, unmute at gain `low` at 313 ms, play at 315 ms |
| normal: empty jack, chip in light sleep | 110 s | 313 ms | the same |

Nothing paused or measured after the sound, playback was still running 4 s later and there were no underruns (the limit for an unchanged plug is 700 ms). Evidence: `evidence/X-wake-standby.log`, `evidence/X-wake-normal.log`, `evidence/X-boot-standby.log`.

Not checked on the board, because no headphones were plugged in (covered by host tests only):

- real headphones at gain `mid` or `high` keeping gain and volume over a wake
- headphones changed, pulled out or put in while the DAC was off (measured again, -30 dB or lower)
- what any of this sounds like, clicks included

After the run the board got the 036 image (45d55b7-dirty) back and its settings by command; `evidence/X-restore.log` (the first `settings differ` there is the resume position left by the test playback, cleared in the second pass).
