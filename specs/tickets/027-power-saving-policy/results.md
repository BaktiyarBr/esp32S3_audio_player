# 027-power-saving-policy results

Board checks not run yet (waiting for the board turn).

Exception to Affected areas: `firmware/aka_walkman/tools/hwlog.py`, shared by all tickets, was changed (allowed by the coordinator). Reason: a paused player goes into light sleep and loses the first bytes sent to it, which would eat commands in everyone's tests. A console line that follows 30 s or more of quiet is now led by two empty lines, sent before the line is due, so its time does not change. Options, exit codes and messages are unchanged; the console answers an empty line with its prompt only (host test `test_empty_line_prints_nothing`).
