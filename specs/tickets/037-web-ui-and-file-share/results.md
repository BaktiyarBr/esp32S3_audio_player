# 037-web-ui-and-file-share results

BLOCKED: waiting for the board turn. Nothing has run on the board yet.

A-1 | PASS | `ninja -j4 -C build` with main/ and components/aka_* recompiled: exit 0, 0 warnings in our code
A-2 | PASS | ctest: 100% tests passed out of 149
E-1 | BLOCKED | board turn
E-2 | BLOCKED | board turn (sets volume 28, not 35: board tests stay at -30 dB or lower)
E-3 | BLOCKED | board turn (writes to /aka-web-test, not to the card root)
E-4 | BLOCKED | board turn
E-5 | BLOCKED | rclone and cadaver are not installed on the build computer; the board turn checks WebDAV with curl
E-6 | HUMAN | iPhone Files app
E-7 | BLOCKED | board turn (there is no `airplay` mode; checked in `local` mode)
E-8 | BLOCKED | board turn; installing needs the new image signed with the test key
E-9 | BLOCKED | board turn
E-10 | HUMAN | cancel an upload; take the card out
R-1 | PASS | ctest: 100% tests passed out of 149
R-2 | BLOCKED | board turn
