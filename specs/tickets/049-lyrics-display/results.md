# 049-lyrics-display results
A-1 | PASS | specs/tickets/049-lyrics-display/evidence/A-1.log
A-2 | PASS | specs/tickets/049-lyrics-display/evidence/A-2.log: 110 of 110 host tests
E-1 | PASS | specs/tickets/049-lyrics-display/evidence/E-1.log
E-2 | PASS | specs/tickets/049-lyrics-display/evidence/E-2.log: "Line 3" large, "Line 2" and "Line 4" small
E-3 | PASS | specs/tickets/049-lyrics-display/evidence/E-3.log: src=lrc lines=60, "Line 1" then "Line 4"
E-4 | PASS | specs/tickets/049-lyrics-display/evidence/E-4.log: src=none, "No lyrics"
E-5 | PASS | specs/tickets/049-lyrics-display/evidence/E-5.log
E-6 | PASS | specs/tickets/049-lyrics-display/evidence/E-6.log: one screen back, to now playing (differs from eval.md's step, see below)
E-7 | PASS | specs/tickets/049-lyrics-display/evidence/E-7.log
R-1 | PASS | specs/tickets/049-lyrics-display/evidence/R-1.log
R-2 | PASS | specs/tickets/049-lyrics-display/evidence/R-2.log: boot ok, no panic

## How the checks were run
- The checks ran on commit 40c474e. One later commit, 6839717, changes only how a CUE track is told
  apart when its file name is very long. It builds with no warnings, passes the 110 host tests, and
  showed the right lyrics on the board (evidence/final-build.log).
- E-2, E-3, E-4, E-6 and R-2 ran in one hwlog.sh call (the board is shared), with `vol 20` and `stop`
  added. Each evidence file is its part of evidence/board.log.
- **E-6 differs from eval.md.** eval.md sends only `ui key mx4 press`. The UI goes back when MX4 is
  released (holding it locks the buttons), so the check sent `ui key mx4 press` and then
  `ui key mx4 release`, which is what the real key produces. It goes back exactly one screen: after the
  release the log has one `ui: screen=now` and no `ui: screen=menu`, which a second step back would
  have opened.
- E-3: for about 60 ms after `seek 8000` the log shows "Line 3" before "Line 4". This is the 50 ms
  allowance for the output buffer: what is heard is still just short of 8000 ms.

## Measurements (evidence/measurements.log)
- UI task, Lyrics screen open: 2288 of 6144 bytes of stack never used. Lyrics task: 5360 of 8192.
- Internal heap free: 89175 bytes idle, 25055 playing 44.1 kHz, 25047 playing 192 kHz. Built without
  lyrics: 90263, 26175, 26151. Lyrics take about 1.1 KB.
- 192 kHz with the Lyrics screen open (it shows "No lyrics" for that file): underruns=0 over 60 s.
- Timing: 10 line changes were drawn 1 to 28 ms after the line's time, by the position the screen uses.
  That position allows 50 ms for the output buffer, which holds about 87 ms at 44.1 kHz and 20 ms at
  192 kHz. Against the sound this gives about 36 ms early to 2 ms late at 44.1 kHz, and about 30 to
  60 ms late at 192 kHz (calculated from the buffer size, not measured on the audio output).

The board was left with `settings reset` done, an empty queue and no saved track.
