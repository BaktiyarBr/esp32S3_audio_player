# 037-web-ui-and-file-share results

Board checks ran on 3655813. 10 of 14 pass, 2 are blocked and 2 are left to the user.

A-1 | PASS | build of 3655813 exit 0, 0 compiler warnings in main/ and components/aka_*
A-2 | PASS | ctest 149 tests: 147 passed in the parallel run, aka_spoken.test_store and aka_tags.test_corrupt timed out there and pass when run alone (0.6 s and 0.3 s)
E-1 | PASS | specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt: /, /settings, /files, /update, /eq and both assets 200
E-2 | PASS | specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt: GET shows volume, POST 200, then 28 (not the eval's 35, which is louder than the -30 dB limit of board tests)
E-3 | PASS | specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt: 20000000 bytes in 19.3 s = 1035 kB/s with nothing playing, listed with that size (into /aka-web-test, not the card root; one run)
E-4 | PASS | specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt: ".." and its spellings 400, nothing made on the card
E-5 | BLOCKED | rclone and cadaver are not installed. WebDAV checked with curl instead (specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt, dav-curl): PROPFIND lists 7 folders, OPTIONS, MKCOL, PUT, COPY, MOVE, DELETE work, bytes come back identical
E-6 | HUMAN | needs an iPhone, which the user does not have; not checked
E-7 | PASS | specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt: 403 with no password, 401 without credentials, 200 with (local mode: there is no airplay mode)
E-8 | BLOCKED | installing is not proven: it needs the image signed with the test key, which the user has not allowed. A wrong signature is refused and the files removed (specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt, E-8-gate)
E-9 | PASS | specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt: setup mode takes 58288 bytes of internal RAM (limit 122880), 6232 not returned after leaving (limit 8192)
E-10 | HUMAN | cancelling and taking the card out are left to the user. An upload cut off by the script left no file and no .part (specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt, interrupted)
R-1 | PASS | same host test run as A-2
R-2 | PASS | specs/tickets/037-web-ui-and-file-share/evidence/web-session.log: aka_walkman: boot ok, no panic line

## Measured on the board (3655813)

| What | Figure |
|---|---|
| Upload, nothing playing (16 KB chunk) | 1035 kB/s (19.3 s); 765 kB/s (26.1 s) before the bigger chunk |
| Internal RAM free: server up, idle / during that upload | 84471 / 67455 bytes |
| Upload while test.flac plays (4 KB chunk) | 20.9 s, about 957 kB/s; download 16.8 s |
| Internal RAM free while playing: before / during the upload | 45015 / 40607 bytes |
| Underruns while playing, upload and download | 0 |

The 16 KB chunk is taken only with at least 80 KB of internal RAM free. With the
server up and idle there is about 2.5 KB more than that, so a build that uses a
little more internal RAM would fall back to 4 KB and upload more slowly. In
setup mode (about 70 KB free) the chunk is always 4 KB; upload speed there was
not measured. FR-2 says 4 KB chunks; the bigger one is a change from that.

## Board afterwards

The 036 image is back (app and otadata) and boots. /aka-web-test is removed, the
update check left no file in /update, no web password is set, and settings,
queue and the one saved network are as before
(specs/tickets/037-web-ui-and-file-share/evidence/board-verdicts.txt, restore-036). Bluetooth was never turned on.
