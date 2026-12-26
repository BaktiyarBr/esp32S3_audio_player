# 013-wavpack-ape-wma results

A-1 | PASS | specs/tickets/013-wavpack-ape-wma/evidence/A-1-build.log
A-2 | PASS | specs/tickets/013-wavpack-ape-wma/evidence/A-2-host-tests.log
E-1 | PASS | specs/tickets/013-wavpack-ape-wma/evidence/E-1.log
E-2 | PASS | specs/tickets/013-wavpack-ape-wma/evidence/E-2.log
E-3 | PASS | specs/tickets/013-wavpack-ape-wma/evidence/E-3.log
E-4 | PASS | specs/tickets/013-wavpack-ape-wma/evidence/E-4.log
E-5 | BLOCKED | image 26676 bytes smaller with APE off (evidence/E-5-size-default.log, E-5-size-apeoff.log); `ERR unsupported` not checked, no APE file on the card (no `mac` encoder), so evidence/E-5-decode-apeoff.log says `ERR not found`
E-6 | BLOCKED | WavPack matches (crc32=bb31c410); test/ape_44100_16.ape is under `missing` (evidence/E-6.log). Other real APE files, not the fixture: evidence/APE-real-files.txt
E-7 | PASS | specs/tickets/013-wavpack-ape-wma/evidence/E-7.log
R-1 | PASS | specs/tickets/013-wavpack-ape-wma/evidence/R-1-host-tests.log
R-2 | PASS | specs/tickets/013-wavpack-ape-wma/evidence/R-2.log
