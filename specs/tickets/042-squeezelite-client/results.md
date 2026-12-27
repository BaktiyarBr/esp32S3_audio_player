# 042-squeezelite-client results

A-1 | PASS | specs/tickets/042-squeezelite-client/evidence/A-1.txt
A-2 | PASS | specs/tickets/042-squeezelite-client/evidence/A-2.txt
E-1 | PASS | specs/tickets/042-squeezelite-client/evidence/E-1.txt (server messages written by hand from squeezelite's headers, not captured from a server)
E-2 | BLOCKED | waiting for the board turn
E-3 | HUMAN | listen at the track changes during the board turn
E-4 | HUMAN | stop and start the server during playback
E-5 | BLOCKED | waiting for the board turn
E-6 | BLOCKED | specs/tickets/042-squeezelite-client/evidence/E-6.txt (build and size pass; `mode list` waits for the board turn)
E-7 | BLOCKED | waiting for the board turn
R-1 | PASS | specs/tickets/042-squeezelite-client/evidence/R-1.txt
R-2 | BLOCKED | waiting for the board turn

## What the board turn can and cannot settle

No Lyrion server address was given, so the board turn runs against
`firmware/aka_walkman/components/aka_lyrion/tools/fake_lms.py` on the build
computer. The fake server was written from the same reading of the protocol as
the player, so a pass shows that the player works on the board, not that it
works with Lyrion.

Only a real server can settle these:

- E-2 as written (a track started on Lyrion), and finding the server by itself.
- Whether Lyrion accepts the player's greeting and picks formats it can play,
  including what it transcodes and how it streams internet radio.
- Whether Lyrion acts on the player's knob and keys (sent as remote keys).
- How Lyrion's volume slider maps to the player's volume, and its "fixed
  volume" setting.
- Titles and artists (Lyrion's JSON interface; not with a password-protected
  server).
- E-3 with a real album, E-4 with a real server, and synchronised groups.

E-5 asks for CPU use from `status`, which shows none; NFR-1 is not measured by
this ticket's checks.
