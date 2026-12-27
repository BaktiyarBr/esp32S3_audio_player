# 027-power-saving-policy results

A-1 | PASS | specs/tickets/027-power-saving-policy/evidence/A-1.log (build exit 0, no compiler warnings in main/ or aka_*)
A-2 | PASS | specs/tickets/027-power-saving-policy/evidence/A-2.log (119/119 host tests)
E-1 | BLOCKED | waits for the board turn
E-2 | BLOCKED | waits for the board turn
E-3 | HUMAN | wake by MX1 and by the encoder, no pop, volume unchanged: left to the user
E-4 | BLOCKED | waits for the board turn
E-5 | PASS | specs/tickets/027-power-saving-policy/evidence/E-5.log
E-6 | BLOCKED | waits for the board turn
E-7 | PASS | specs/tickets/027-power-saving-policy/evidence/E-7.log
R-1 | PASS | specs/tickets/027-power-saving-policy/evidence/A-2.log
R-2 | BLOCKED | waits for the board turn

A-1 and A-2 were run again at abebfa0, after main with ticket 035 was merged in: no warnings, 120/120 host tests.

No board check has run yet, on this branch or before it.

Exception to Affected areas: `firmware/aka_walkman/tools/hwlog.py`, shared by all tickets, was changed (allowed by the coordinator). Reason: a paused player goes into light sleep and loses the first bytes sent to it, which would eat commands in everyone's tests. A console line that follows 30 s or more of quiet is now led by two empty lines, sent before the line is due, so its time does not change. Options, exit codes and messages are unchanged; the console answers an empty line with its prompt only (host test `test_empty_line_prints_nothing`).
