# 054-screen-looks-base results

A-1 | PASS | specs/tickets/054-screen-looks-base/evidence/A-1.txt (idf.py build exit 0, no compiler warnings in main/ or components/, image 0x30e540 fits the 6 MB app partition)
A-2 | PASS | specs/tickets/054-screen-looks-base/evidence/A-2.txt (203/203 host tests)
A-3 | PASS | specs/tickets/054-screen-looks-base/evidence/A-3.txt (format_check: 1127 files formatted)
E-1 | PASS | specs/tickets/054-screen-looks-base/evidence/E-1.txt (type pictures within 40 pixels of the mock-up, two boxes for the Japanese sample)
E-2 | PASS | specs/tickets/054-screen-looks-base/evidence/E-2.txt (8 scenes in both looks within 40 pixels of render.js)
E-3 | BLOCKED | board not connected, steps 1-2 not run on the final code; step 3 passes on the host (evidence/E-1.txt). Earlier board run on older code: passed (evidence/E-3.log.txt, E-3-2.log.txt, E-3.png)
E-4 | BLOCKED | board not connected, step 1 not run on the final code; step 2 passes on the host (evidence/E-1.txt). Earlier board run on older code: failed, one "ui: slow draw" (106 ms, rerun 74 ms) on the frame after the MPD screen switched the mode, as Wi-Fi started (evidence/E-4.log.txt, E-4-rerun.log.txt); main's firmware showed 93 ms at the same step (evidence/E-4-main.log.txt)
E-5 | HUMAN | left to the user: turn through menu and settings in both looks, readable at arm's length, no smearing
E-7 | PASS | specs/tickets/054-screen-looks-base/evidence/E-7.txt (2000 random drawings identical byte for byte, earlier aka_lcd tests and golden pictures unchanged)
E-8 | PASS | specs/tickets/054-screen-looks-base/evidence/E-8.txt (24 files of aka_lcd and aka_ui end in -O2; no optimization line in the sdkconfig.defaults diff)
E-6 | PASS | specs/tickets/054-screen-looks-base/evidence/E-6.txt (long label scrolls beside its value, 0 rows shows a notice, look=7 reads as Cassette)
R-1 | PASS | specs/tickets/054-screen-looks-base/evidence/R-1.txt (203/203 host tests)
R-2 | BLOCKED | board not connected, not run on the final code. Earlier board run on older code: passed, boot ok and no panic line (evidence/R-2.log.txt)
R-3 | BLOCKED | board not connected, not run on the final code. Earlier board run on older code: failed, /sdcard/test.flac is not on the card (evidence/R-3.log.txt); an MP3 from the card played 30 s with underruns=0 (evidence/R-3-mp3.log.txt)
