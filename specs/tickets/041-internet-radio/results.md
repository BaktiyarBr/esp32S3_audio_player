# 041-internet-radio results
A-1 | PASS | build of commit 6889401 exit 0, 0 compiler warnings in main/ and components/aka_*; image 0x288b40 bytes, fits the 6 MB ota_0
A-2 | PASS | host tests: ctest 150/150, with aka_stream test_parsers, test_filter, test_stream, test_radio and aka_screen_stations test_stations_screen
E-1 | PASS | specs/tickets/041-internet-radio/evidence/radio.log: title logged, playing after 584 ms, underruns=0 after 30 s
E-2 | PASS | specs/tickets/041-internet-radio/evidence/radio-lcd1.png: Stations screen with the saved station; radio list prints it (specs/tickets/041-internet-radio/evidence/radio.log)
E-3 | PASS | specs/tickets/041-internet-radio/evidence/radio.log: test server restarted, radio: reconnect n=1..3, audio resumes after under 1 s of silence (judged again from the log: the script's first rule also counted the expected "connect failed" warnings)
E-4 | PASS | specs/tickets/041-internet-radio/evidence/radio.log: self-signed HTTPS gives radio: tls error, the board keeps running
E-5 | HUMAN | listening is left to the user. Without a listener, specs/tickets/041-internet-radio/evidence/public.log: public HTTPS MP3 station for 180 s, underruns=0, no reconnect; sound started 4.2 s after radio play (NFR-1 asks for 4 s)
E-6 | PASS | test_parsers: test_icy_three_blocks (metaint 16000, 3 blocks) and test_m3u_with_extinf pass
E-7 | PASS | specs/tickets/041-internet-radio/evidence/radio.log: PSRAM used 1200728, internal used 41352 (81627 free before, 40275 while streaming), start 584 ms
E-8 | PASS | specs/tickets/041-internet-radio/evidence/radio.log: index.html gives radio: unsupported
R-1 | PASS | the host tests from before still pass (same run as A-2, 150/150)
R-2 | PASS | specs/tickets/041-internet-radio/evidence/radio.log: aka_walkman: boot ok once, no Guru Meditation, abort() or second reset
