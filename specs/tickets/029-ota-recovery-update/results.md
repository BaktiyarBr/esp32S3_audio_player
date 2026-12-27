# 029-ota-recovery-update results

A-1 | PASS | specs/tickets/029-ota-recovery-update/evidence/A-1.log (clean build exit 0, no compiler warnings in main/ or aka_*)
A-2 | PASS | specs/tickets/029-ota-recovery-update/evidence/A-2.log (114/114 host tests)
E-1 | PASS | specs/tickets/029-ota-recovery-update/evidence/ota-host-tests.log
E-2 | BLOCKED | specs/tickets/029-ota-recovery-update/evidence/E-2.log (waiting for board turn; passed on the earlier build)
E-3 | BLOCKED | specs/tickets/029-ota-recovery-update/evidence/X-1.log (waiting for board turn)
E-4 | BLOCKED | specs/tickets/029-ota-recovery-update/evidence/board-step4a.log (waiting for board turn)
E-5 | HUMAN | recovery app on the display and MX1 at power-up, left to the user
E-6 | HUMAN | power pulled during an SD update, left to the user
E-7 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-7.log
E-8 | BLOCKED | specs/tickets/029-ota-recovery-update/evidence/X-1.log (waiting for board turn)
E-10 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-10.log (recovery.bin 394768 bytes)
E-9 | PASS | specs/tickets/029-ota-recovery-update/evidence/ota-host-tests.log
R-1 | PASS | specs/tickets/029-ota-recovery-update/evidence/A-2.log
R-2 | BLOCKED | specs/tickets/029-ota-recovery-update/evidence/R-2.log (waiting for board turn; passed on the earlier build)

## Open failure (X-1, an extra check)

Music was playing, then `ota sd` was typed. Playback stopped, the update task
started, and the signed 0.0.4 image was refused with `ota: signature invalid`
(evidence/X-1.log). Nothing was erased or switched.

**The cause is not known.** It was looked for off the board only.

- The files were right: they verify on a computer against the public key in the
  firmware, and the card held the same bytes (CRC-32, evidence/X-1-after.log).
- One install was accepted (E-2, run by the check at start, 3 s after start) and
  one refused (from the console, 238 s after start, after music, another image).
  Three things differed, so none of them is shown to matter.
- From the code: the key import did not fail (it would have logged a line), and
  an error reported by the hash driver would have given `flash error`. Nothing
  calls `esp_pm_configure()`, so the clock does not change and there is no light
  sleep. No other component of this project calls the crypto library. The check
  multiplies on the RSA hardware without its interrupt.
- Still possible: a wrong hash (bytes read wrong, or SHA or its DMA) or a wrong
  verdict on a right hash (hardware multiply, or memory).

A test build now logs `ota: verify psa=...` and `ota: diag ...` on a refusal,
which tells these apart (components/aka_ota/aka_ota_diag.c). Not yet run on the
board.

## Seen on the board

All on the build before main was merged in and before the `ota: diag` line.

- Test build option: `CONFIG_AKA_OTA_SERIAL_PUT=y` (off by default) put the
  files on the card over serial.
- Rollback, not E-4 as written (image written to ota_1 and `otadata` crafted
  over serial): a crashing 0.0.3 image went back to ota_0 with `ota: rollback`
  (evidence/board-step4a.log); a good image was confirmed 30 s after start
  (evidence/board-step4b.log). The crash image was built without core dump to
  flash, and so without `aka_diag`; the coredump partition is unchanged.
- `ota recovery` started the recovery app and a reset came back to the player
  (evidence/board-step3a.log, board-step3b.log).
- E-2 installed 1388192 bytes in 8.7 s from the start of the update task.
- Internal heap: 57823 bytes free during playback; 65611 (largest block 31744)
  when the update task started; 72223 during the install; lowest 40648.
- No `task_wdt` or `wdt:` line in any log.
- Afterwards: no file left in `/update` (the empty folder remains), a normal
  build on ota_0 with `boot ok`, settings reset, first 4 KB of ota_1 erased.
  The recovery app stays in the factory partition, with this worktree's test key.

## Rollback limit (FR-4)

An image that dies in ESP-IDF's start-up, before the flash driver is ready, is
not rolled back: it restarts over and over and only a serial flash gets out.
Closing this takes `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` and a serial flash
of the new bootloader. docs/ota.md says the same.
