# 010-mp3-decoder results

A-1 | PASS | specs/tickets/010-mp3-decoder/evidence/A-1.txt: idf.py build exit 0, no compiler warnings, also from an empty build folder
A-2 | PASS | specs/tickets/010-mp3-decoder/evidence/A-2.txt: host tests 46/46, including aka_codec_mp3.test_mp3
E-1 | PASS | specs/tickets/010-mp3-decoder/evidence/E-1.txt: rms_l=rms_r=-9.02 dBFS (manifest -9.01), frames=442368 (manifest 441000, diff 1368)
E-2 | PASS | specs/tickets/010-mp3-decoder/evidence/E-2.txt: decode_ms=972 (limit 5000)
E-3 | PASS | specs/tickets/010-mp3-decoder/evidence/E-3.txt: codec: seek req=220500 got=220032 (diff 468)
E-4 | PASS | specs/tickets/010-mp3-decoder/evidence/E-4.txt: heap_int_free down 88 bytes, heap_psram_free unchanged
E-5 | PASS | specs/tickets/010-mp3-decoder/evidence/E-5.txt: codec: mp3 delay=576 padding=792; 576 is the LAME tag value that lame reports
E-6 | PASS | specs/tickets/010-mp3-decoder/evidence/E-6.txt: aka_codec_mp3 host test, 14 tests, 0 failures, 0.02 s
R-1 | PASS | specs/tickets/010-mp3-decoder/evidence/R-1.txt: host tests 46/46
R-2 | PASS | specs/tickets/010-mp3-decoder/evidence/R-2.txt: aka_walkman: boot ok, no panic lines (only the normal rst:0x1 POWERON)
