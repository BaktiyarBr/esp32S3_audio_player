# 044-mpd-client results

A-1 | PASS | specs/tickets/044-mpd-client/evidence/A-1.log
A-2 | PASS | specs/tickets/044-mpd-client/evidence/A-2.log
E-1 | PASS | specs/tickets/044-mpd-client/evidence/E-1.log
E-2 | PASS | specs/tickets/044-mpd-client/evidence/fake.log
E-3 | PASS | specs/tickets/044-mpd-client/evidence/fake.log
E-4 | HUMAN | a real MPD with a streaming output: browse, play, skip, listen
E-5 | PASS | specs/tickets/044-mpd-client/evidence/E-5.log
E-6 | PASS | specs/tickets/044-mpd-client/evidence/fake.log
R-1 | PASS | specs/tickets/044-mpd-client/evidence/A-2.log
R-2 | PASS | specs/tickets/044-mpd-client/evidence/real.log

## Board run

Image of commit 7729ad9, app and otadata only, then the 036 image again. Every
verdict of the board script is in `evidence/board-verdicts.txt`. Volume 20
(about -47 dB). The player joined the network it had saved (eval E-2 names
`AKA_TEST_SSID`; those were not set).

- E-2: 125 artists listed in 34 ms; 50 tracks in 70 ms (NFR-1).
- Sound: the level meters show signal on both channels while streaming (28 px
  each) and none while paused (`fake-lcd*.png`, `real-lcd*.png`). 0 underruns.
  Nobody listened to it.

Free internal RAM at each `status` line (a sample, not a low-water mark); the
largest free block was 31744 bytes at every one:

| State | MP3 stream | FLAC stream |
|---|---|---|
| Idle in the MPD mode | 71255 | 71251 |
| Streaming, lowest sample | 36263 | 36227 |

Static internal RAM is 608 bytes more than on main. Bluetooth was off; it was not
tried on.

## Found on the board and fixed

- A FLAC stream that was already running (after pause, next, previous, or a late
  join) failed to decode: silence, no message
  (`evidence/real-before-flac-fix.log`). The player's FLAC decoder wants frames
  numbered from 0. The MPD component now numbers them again.
- A decode error could end as a silent stop; it now shows
  "MPD: playback failed".

Known limit: a broken file that is played directly (not from the queue) while an
MPD stream plays shows "MPD: playback failed" besides the player's own error.

## Fake server and real server

`tools/fake_mpd.py` is a stand-in written for this ticket. It shows that the
player speaks the protocol as this ticket understands it, not how every MPD
behaves.

Also run against a real MPD 0.25.1 of our own with a generated library, a
password and a FLAC HTTP output with a software mixer:

- on a computer (`evidence/E-1-real-mpd.log`): listing, paging, search, names
  with quotes and a backslash, the queue, errors and idle behaved as with the
  stand-in;
- on the player (`evidence/real.log`): browsing, FLAC sound, another client's
  volume, skip, pause and resume, next, seek, previous, `ACK` errors, a local
  file taking over, the hidden password.

Only the owner's own server can settle these:

- E-4: browsing, playing and skipping on their library, and how it sounds.
- Their server's version, password and permissions.
- Their HTTP output's encoder. MP3, FLAC, Ogg Vorbis, Opus and AAC can play;
  an uncompressed (WAV) output cannot.
- The 1 s limit for a page of 50 (NFR-1) on a large library.
- Whether their output has a software mixer, in which case MPD's volume changes
  the loudness of the stream itself. The player never applies MPD's volume to
  its own.
