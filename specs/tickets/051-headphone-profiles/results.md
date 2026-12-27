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
- As before the gate: a plug measured again after `dac off` or a fault keeps its volume if the impedance agrees, so headphones of the same impedance swapped while the DAC was off pass as the same.
- Under a wake that was given up on, a profile change can remove preamp attenuation from running sound; it stays under the gate.
- While the gate holds, `hp status` and the menu report the gain asked for, not the low gain on the chip.
- An audio restart during playback now pauses it for a few seconds while the headphones are measured again.
