# 054-screen-looks-base results

A-1 | PASS | specs/tickets/054-screen-looks-base/evidence/A-1.txt (idf.py build exit 0, no compiler warnings, image 0x30e010 fits the 6 MB app partition)
A-2 | PASS | specs/tickets/054-screen-looks-base/evidence/A-2.txt (202/202 host tests)
A-3 | PASS | specs/tickets/054-screen-looks-base/evidence/A-3.txt (format_check: 1126 files formatted)
E-1 | PASS | specs/tickets/054-screen-looks-base/evidence/E-1.txt (type pictures; two boxes for the Japanese sample)
E-2 | PASS | specs/tickets/054-screen-looks-base/evidence/E-2.txt (both looks within 40 pixels of render.js)
E-3 | PASS | specs/tickets/054-screen-looks-base/evidence/E-3.log.txt, specs/tickets/054-screen-looks-base/evidence/E-3-2.log.txt, specs/tickets/054-screen-looks-base/evidence/E-3.png (dump shows LOUD TYPE, look=1 after the restart, may_move as expected)
E-4 | FAIL | specs/tickets/054-screen-looks-base/evidence/E-4.log.txt, specs/tickets/054-screen-looks-base/evidence/E-4-rerun.log.txt: one "ui: slow draw" (106 ms, again 74 ms) on the frame after the MPD screen switches the mode; screen, back and lock are fine. Main's firmware does the same at this step (93 ms): specs/tickets/054-screen-looks-base/evidence/E-4-main.log.txt
E-5 | HUMAN | left to the user: turn through menu and settings in both looks, readable at arm's length, no smearing
E-6 | PASS | specs/tickets/054-screen-looks-base/evidence/E-6.txt (long label scrolls beside its value, 0 rows shows a notice, look=7 reads as Cassette)
R-1 | PASS | specs/tickets/054-screen-looks-base/evidence/R-1.txt
R-2 | PASS | specs/tickets/054-screen-looks-base/evidence/R-2.log.txt (boot ok, no panic line)
R-3 | FAIL | specs/tickets/054-screen-looks-base/evidence/R-3.log.txt: /sdcard/test.flac is not on the card (codec: open errno=2). An MP3 from the card played 30 s with underruns=0: specs/tickets/054-screen-looks-base/evidence/R-3-mp3.log.txt
