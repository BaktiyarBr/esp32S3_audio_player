# 044-mpd-client results

A-1 | PASS | specs/tickets/044-mpd-client/evidence/A-1.log
A-2 | PASS | specs/tickets/044-mpd-client/evidence/A-2.log
E-1 | PASS | specs/tickets/044-mpd-client/evidence/E-1.log
E-2 | BLOCKED | waiting for the board turn
E-3 | BLOCKED | waiting for the board turn
E-4 | HUMAN | a real MPD with a streaming output: browse, play, skip, listen
E-5 | PASS | specs/tickets/044-mpd-client/evidence/E-5.log
E-6 | BLOCKED | waiting for the board turn
R-1 | PASS | specs/tickets/044-mpd-client/evidence/A-2.log
R-2 | BLOCKED | waiting for the board turn

## Fake server and real server

`tools/fake_mpd.py` is a stand-in written for this ticket. It shows that the
player speaks the protocol as this ticket understands it, not how every MPD
behaves.

Also run on a computer, not on the player: the client's socket and protocol code
against a real MPD 0.25.1 with a generated library
(`evidence/E-1-real-mpd.log`): listing, paging, search, names with quotes and a
backslash, the queue, errors and idle all behaved as with the stand-in.

Only the owner's own server can settle these:

- E-4: browsing, playing and skipping on their library, and how it sounds.
- Their server's version, password and permissions.
- Their HTTP output's encoder. MP3, FLAC, Ogg Vorbis, Opus and AAC can play;
  an uncompressed (WAV) output cannot.
- The 1 s limit for a page of 50 (NFR-1) on a large library.
- Whether their output has a software mixer, in which case MPD's volume changes
  the loudness of the stream itself. The player never applies MPD's volume to
  its own.
