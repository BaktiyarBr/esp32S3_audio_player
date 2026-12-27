# 028-self-test-diagnostics results
A-1 | PASS | specs/tickets/028-self-test-diagnostics/evidence/A-1.log
A-2 | PASS | specs/tickets/028-self-test-diagnostics/evidence/A-2.log
E-1 | PASS | specs/tickets/028-self-test-diagnostics/evidence/E-1.log
E-2 | HUMAN | left to the user: boot with the SD card removed, expect selftest: sd=FAIL:no card and the screen E01 NO SD
E-3 | PASS | specs/tickets/028-self-test-diagnostics/evidence/E-3.log, E-3.png
E-4 | PASS | specs/tickets/028-self-test-diagnostics/evidence/E-4.log
E-5 | PASS | specs/tickets/028-self-test-diagnostics/evidence/E-5.log
E-6 | PASS | specs/tickets/028-self-test-diagnostics/evidence/E-6.log: audio-fault recovery is covered by host tests only, it cannot be triggered on the board
E-7 | PASS | specs/tickets/028-self-test-diagnostics/evidence/E-7.log
R-1 | PASS | specs/tickets/028-self-test-diagnostics/evidence/R-1.log
R-2 | PASS | specs/tickets/028-self-test-diagnostics/evidence/R-2.log

All board checks ran on build 4c7ac59. E-1, E-3 and R-2 shared one board call; E-4 and E-5 each
used one call with the crash, the reboot and the read-back. The board was left on the normal build
(CONFIG_AKA_CRASH_TEST not set). crash-1.txt and crash-2.txt from E-4 and E-5 stay on the card.

## Measurements (specs/tickets/028-self-test-diagnostics/evidence/measurements.log)

- Self-test: 135 ms, in its own task after the modules have started, so boot ok is not delayed.
- UI task free stack: at least 2456 of 6144 bytes (SYSINFO screen open while playing).
- Internal heap: 115635 bytes free idle, 51539 while playing 24/192. main without this ticket
  (ce37aac): 132263 and 68207, so the ticket costs about 16.6 KB.
- 192 kHz / 24 bit FLAC with the task watchdog active: underruns=0, no watchdog line.
- After a crash, the boot that writes the crash file takes about 1.7 s longer to reach the
  self-test line, and one screen draw is slow (400 to 600 ms). This happens once per crash.

## Not verified

- FR-5 on hardware: whether the track really resumes after a DAC clock fault.
- The E02 and the "E?? <name>" screens have not been seen on the board (no way to make a check fail there).
