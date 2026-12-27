# 029-ota-recovery-update results

A-1 | PASS | specs/tickets/029-ota-recovery-update/evidence/A-1.log (build and clean full build exit 0, no compiler warnings in main/ or aka_*)
A-2 | PASS | specs/tickets/029-ota-recovery-update/evidence/A-2.log (108/108 host tests)
E-1 | PASS | specs/tickets/029-ota-recovery-update/evidence/ota-host-tests.log
E-2 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-2.log (test build with CONFIG_AKA_OTA_SERIAL_PUT=y)
E-3 | BLOCKED | specs/tickets/029-ota-recovery-update/evidence/X-1.log (not run on the board: board work stopped after X-1)
E-4 | BLOCKED | specs/tickets/029-ota-recovery-update/evidence/board-step4a.log (not run as written: board work stopped after X-1)
E-5 | HUMAN | recovery app on the display and MX1 at power-up, left to the user
E-6 | HUMAN | power pulled during an SD update, left to the user
E-7 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-7.log
E-8 | BLOCKED | specs/tickets/029-ota-recovery-update/evidence/X-1.log (not run: board work stopped after X-1; no 3 MB time)
E-9 | PASS | specs/tickets/029-ota-recovery-update/evidence/ota-host-tests.log
E-10 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-10.log (recovery.bin 394624 bytes)
R-1 | PASS | specs/tickets/029-ota-recovery-update/evidence/A-2.log
R-2 | PASS | specs/tickets/029-ota-recovery-update/evidence/R-2.log

## Open failure (X-1, an extra check)

Music was playing, then `ota sd` was typed. Playback stopped, the update task
started, and the signed 0.0.4 image was refused with `ota: signature invalid`
(evidence/X-1.log). Nothing was erased or switched.

- The files were right: the two files on the card had the CRC-32 of the signed
  files (evidence/X-1-after.log), those verify on a computer against the
  firmware's public key, and every image holds that key.
- The cause is not known. The key import did not fail; `psa_verify_hash` did,
  and its status was not logged. It is logged now (commit 9a13dd6, not yet run
  on the board).
- The one install that succeeded on the board (E-2) ran at start-up. An install
  asked for later has not succeeded yet, with or without music before.

## Seen on the board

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
