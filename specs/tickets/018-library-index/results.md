# 018-library-index results
A-1 | PASS | specs/tickets/018-library-index/evidence/A-1.txt
A-2 | PASS | specs/tickets/018-library-index/evidence/A-2.txt
E-1 | BLOCKED | the 500-track library is not on the card and could not be copied there; measured on the card's 33 tracks: first scan scan_ms=346 (specs/tickets/018-library-index/evidence/E-1.txt)
E-2 | BLOCKED | needs the 500-track library (tracks=500); on 33 tracks the unchanged rescans took scan_ms=48 and 52 (specs/tickets/018-library-index/evidence/E-2.txt)
E-3 | BLOCKED | needs tracks=500; got loaded tracks=33, 3 ms after the module init line (specs/tickets/018-library-index/evidence/E-3.txt)
E-4 | PASS | specs/tickets/018-library-index/evidence/E-4.txt
E-5 | PASS | specs/tickets/018-library-index/evidence/E-5.txt
E-6 | BLOCKED | the 20000-track library is not on the card; on 33 tracks: search ms=0, 3848 bytes of PSRAM (specs/tickets/018-library-index/evidence/E-6.txt). Extra, 20000 synthetic tracks in PSRAM on the board: 2.9 MB held, searches 24-34 ms (specs/tickets/018-library-index/evidence/extra-measurements.txt)
E-7 | HUMAN | left to the user: pull the card during a scan; add x.mp3 without tags and rescan
R-1 | PASS | specs/tickets/018-library-index/evidence/R-1.txt
R-2 | PASS | specs/tickets/018-library-index/evidence/R-2.txt
