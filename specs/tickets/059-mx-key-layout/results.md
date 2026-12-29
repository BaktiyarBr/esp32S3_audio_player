# 059-mx-key-layout results

A-1 | PASS | specs/tickets/059-mx-key-layout/evidence/A-1.txt (idf.py build exit 0 and no compiler warnings, also after a full rebuild)
A-2 | PASS | specs/tickets/059-mx-key-layout/evidence/A-2.txt (203/203 host tests)
A-3 | PASS | specs/tickets/059-mx-key-layout/evidence/A-3.txt (format_check: 1127 files formatted)
E-1 | PASS | specs/tickets/059-mx-key-layout/evidence/E-1.txt (ladder 0 and 1 at 520 and 640 press MX1, MX4, MX2, MX3, one event each)
E-2 | PASS | specs/tickets/059-mx-key-layout/evidence/E-2.txt (SW2 held 800 ms gives MX4 long and locks; SW3 and SW4 repeat MX2 and MX3, no lock)
E-3 | PASS | specs/tickets/059-mx-key-layout/evidence/E-3.txt (test_key_map and test_console pass, both unchanged)
E-4 | PASS | specs/tickets/059-mx-key-layout/evidence/E-4.txt (test_slots passes unchanged; only a comment line differs in aka_ota)
E-5 | PASS | specs/tickets/059-mx-key-layout/evidence/E-5.txt (features.md table, ota.md and comments match rd.md)
E-6 | PASS | specs/tickets/059-mx-key-layout/evidence/E-6.txt (no file in screens or aka_ui changed)
E-7 | HUMAN | left to the user: the four keys and the lock while an album plays, and the recovery app with bottom left held at power-up
E-8 | PASS | specs/tickets/059-mx-key-layout/evidence/E-8.txt (both keys, a joining key and a failed read, with the new ids)
R-1 | PASS | specs/tickets/059-mx-key-layout/evidence/R-1.txt (203/203 host tests, untouched components included)
R-2 | BLOCKED | specs/tickets/059-mx-key-layout/evidence/R-2.txt (hwlog.sh exit 3, NO_BOARD: the board is not connected)
