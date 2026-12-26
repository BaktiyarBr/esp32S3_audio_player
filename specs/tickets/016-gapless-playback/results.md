# 016-gapless-playback results

A-1 | PASS | specs/tickets/016-gapless-playback/evidence/A-1.txt
A-2 | PASS | specs/tickets/016-gapless-playback/evidence/A-2.txt
E-1 | PASS | specs/tickets/016-gapless-playback/evidence/E-1.txt (tap_crc32=b9872e4a frames=882000, as in the manifest)
E-2 | FAIL | specs/tickets/016-gapless-playback/evidence/E-2.txt (gap_ms=233, limit 150; where the time goes: evidence/E-2-breakdown.txt)
E-3 | PASS | specs/tickets/016-gapless-playback/evidence/E-3.txt
E-4 | PASS | specs/tickets/016-gapless-playback/evidence/E-4.txt (gapless off: gap_ms=135)
E-5 | HUMAN | specs/tickets/016-gapless-playback/evidence/E-5.txt (listen on headphones; the commands are in the file)
E-6 | PASS | specs/tickets/016-gapless-playback/evidence/E-6.txt (underruns=0; this 192000->96000 change logged gap_ms=157, also over FR-3's 150)
E-7 | PASS | specs/tickets/016-gapless-playback/evidence/E-7.txt (free memory compared in equal states: idle 193487 after each of 5 rounds, 193511 at boot; the eval's own status call is taken during playback)
R-1 | PASS | specs/tickets/016-gapless-playback/evidence/R-1.txt
R-2 | PASS | specs/tickets/016-gapless-playback/evidence/R-2.txt
