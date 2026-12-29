# 058-hold-mx1-for-sources results

A-1 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/A-1.txt (idf.py build exit 0, no compiler warnings in main/ or components/; the tester also did a full fresh build)
A-2 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/A-2.txt (210/210 host tests)
A-3 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/A-3.txt (format_check: 1153 files formatted)
E-1 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/E-1.txt (sources after the long event, before the release; a short press leaves home on top)
E-2 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/E-2.txt (cases a to e: one play/pause on release, none otherwise)
E-3 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/E-3.txt (no AKA_KEY_SRC left; PIN_BOOT_KEY only in board_pins.h and KEPT_PINS)
E-4 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/E-4.txt ("input inject src press" is refused and posts nothing)
E-5 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/E-5.txt (no SRC or MX name in a display text; "Hold pause" on both USB screens)
E-6 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/E-6.txt (features.md section 6 and the README controls line)
E-7 | BLOCKED | specs/tickets/058-hold-mx1-for-sources/evidence/E-7.txt (board check: /dev/ttyUSB0 was not to be touched)
E-8 | HUMAN | left to the user: the two USB storage texts in both looks, and leaving through Sources to Local SD
E-9 | HUMAN | left to the user: SW5 does not wake the player, play/pause does, flashing works
E-10 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/E-10.txt (locked: only refused events; held twice: sources, then MX4 to home; animation: ends on About)
R-1 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/R-1.txt (MX2, MX3, MX4 and knob tests pass; only removed SRC cases and renamed display texts changed)
R-2 | PASS | specs/tickets/058-hold-mx1-for-sources/evidence/R-2.txt (check_pins.py exit 0)
R-3 | BLOCKED | specs/tickets/058-hold-mx1-for-sources/evidence/R-3.txt (board boot log: /dev/ttyUSB0 was not to be touched)
