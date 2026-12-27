# 041-internet-radio results
A-1 | PASS | build of commit 6889401 exit 0, 0 compiler warnings in main/ and components/aka_* (the clean build of 025b843 by the tester too); image 0x288b40 bytes, fits the 6 MB ota_0
A-2 | PASS | host tests: ctest 150/150, with aka_stream test_parsers, test_filter, test_stream, test_radio and aka_screen_stations test_stations_screen
E-1 | BLOCKED | waiting for the board turn
E-2 | BLOCKED | waiting for the board turn
E-3 | BLOCKED | waiting for the board turn
E-4 | BLOCKED | waiting for the board turn
E-5 | HUMAN | five minutes of listening to a public HTTPS station, with a person at the board
E-6 | PASS | test_parsers: test_icy_three_blocks (metaint 16000, 3 blocks) and test_m3u_with_extinf pass
E-7 | BLOCKED | waiting for the board turn
E-8 | BLOCKED | waiting for the board turn
R-1 | PASS | the host tests from before still pass (same run as A-2, 150/150)
R-2 | BLOCKED | boot check, waiting for the board turn
