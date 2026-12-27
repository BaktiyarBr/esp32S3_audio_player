# 029-ota-recovery-update results

A-1 | PASS | specs/tickets/029-ota-recovery-update/evidence/A-1.log (clean build from defaults exit 0, no compiler warnings in main/ or aka_*)
A-2 | PASS | specs/tickets/029-ota-recovery-update/evidence/A-2.log (116/116 host tests)
E-1 | PASS | specs/tickets/029-ota-recovery-update/evidence/ota-host-tests.log
E-2 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-2.log (0.0.1 flashed, `update ok version=0.0.2 slot=ota_1`, after the reboot `fw=0.0.2`)
E-3 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-3.log (changed .sig: `signature invalid`; 0.0.1 over 0.0.2: `version not newer`; no slot change)
E-4 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-4.log (0.0.3 installed, `abort()` at start, `ota: rollback`, running 0.0.2 again)
E-5 | HUMAN | recovery app on the display and MX1 at power-up, left to the user
E-6 | HUMAN | power pulled during an SD update, left to the user
E-7 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-7.log
E-8 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-8.log (3145728 bytes; first `ota:` line at 1824 ms, `update ok` at 18361 ms: 16.5 s)
E-10 | PASS | specs/tickets/029-ota-recovery-update/evidence/E-10.log (recovery.bin 394912 bytes; boot decision in ota-host-tests.log)
E-9 | PASS | specs/tickets/029-ota-recovery-update/evidence/ota-host-tests.log
R-1 | PASS | specs/tickets/029-ota-recovery-update/evidence/A-2.log
R-2 | PASS | specs/tickets/029-ota-recovery-update/evidence/R-2.log (`boot ok`, no Guru Meditation, abort() or panic line)

The board checks flashed only the app (ota_0) and `otadata`, never the
bootloader, so where eval.md says `hwlog.sh -f` the image was written with
esptool and `hwlog.sh` was run without `-f`. The update files were put on the
card over serial (`CONFIG_AKA_OTA_SERIAL_PUT=y`, off by default). For E-4 the
crash image was built without core dump to flash, and so without `aka_diag`.

## Found and fixed: a good update refused after music

Music was playing, `ota sd` was typed, and a correctly signed image was refused
with `signature invalid` (specs/tickets/029-ota-recovery-update/evidence/X-1.log).

**Cause.** ESP-IDF 6.1 gives SHA and AES one DMA channel. Its driver
(`esp_crypto_shared_gdma.c`) says `gdma_connect()` resets the sending side; it
only selects the peripheral. The channel is taken at the first SHA or AES after a
start. When audio output has just given that channel back, its FIFO still holds
samples, which are hashed ahead of the data. The hash is wrong, so a good
signature does not match.

**Seen on the board** (specs/tickets/029-ota-recovery-update/evidence/X-1-diagnosis.log):

- Without the fix, the first install after music was refused in 5 of 5 runs
  (the original one, r1, r3, r7, r9), with two different images. In r1, r3, r7
  and r9 the bytes hashed had the right CRC-32, and the SHA-256 was a different
  wrong one each time.
- The same command again in the same boot was accepted (r2, r4, r10).
- With SHA first used before the music (r5), or with no music at all (r6), the
  install was accepted. Time since the start makes no difference.
- The channel's FIFO held 44 to 48 bytes when SHA took it in a refused run (r7,
  r9), and nothing in the retry (r10).
- With the reset added, the original sequence was accepted twice (r11, r12).

**Fix.** `components/aka_ota/aka_ota_dma.c` resets the channel when SHA or AES
connects to it (linker wrap of `gdma_connect`). What is accepted and refused is
unchanged: with the fix, a wrongly signed update (the first SHA after music), a
corrupted one and an unsigned one are refused (specs/tickets/029-ota-recovery-update/evidence/X-2.log). It also protects any
later use of SHA or AES in the player. It should go when ESP-IDF resets the
channel itself.

## Rollback limit (FR-4)

An image that dies in ESP-IDF's start-up, before the flash driver is ready, is
not rolled back: it restarts over and over and only a serial flash gets out.
Closing this takes `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` and a serial flash
of the new bootloader. docs/ota.md says the same.

## Left on the board

A normal build of `a4579f2` (the code of this ticket, no test options) on ota_0,
`boot ok`. The update files were removed from the card (the empty `/update`
folder remains), ota_1 is erased, and the settings (NVS) and `otadata` were
written back from the copy taken before the first board command; `settings list`
matches it. The bootloader, partition table, coredump and recovery partitions
read back identical to that copy (evidence/restore-*.log). The recovery app is
still the earlier build, with this ticket's test key.
