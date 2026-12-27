# 042-squeezelite-client results

A-1 | PASS | specs/tickets/042-squeezelite-client/evidence/A-1.txt
A-2 | PASS | specs/tickets/042-squeezelite-client/evidence/A-2.txt
E-1 | PASS | specs/tickets/042-squeezelite-client/evidence/E-1.txt (server messages written by hand from squeezelite's headers, not captured from a server)
E-2 | BLOCKED | no Lyrion server (AKA_TEST_LMS). Against the fake server on the board it passed: connected, played over 10 minutes, 10 stats lines all underruns=0 (specs/tickets/042-squeezelite-client/evidence/E-2.log)
E-3 | HUMAN | nobody listened. Log only: each next track was asked for before the output ran dry, underruns=0 (specs/tickets/042-squeezelite-client/evidence/E-2-server.log)
E-4 | HUMAN | nobody listened. Log only: 7 server stops, "server lost" at once, connected again 4.0 to 7.1 s after the server was back (specs/tickets/042-squeezelite-client/evidence/E-4-timeline.log)
E-5 | BLOCKED | the CPU limit cannot be read: status shows no CPU figure. Memory limits are met: internal 78740 (limit 102400), PSRAM 1222372 (limit 2097152), not returned 6348/208 (limits 8192/65536) (specs/tickets/042-squeezelite-client/evidence/E-5.log)
E-6 | PASS | specs/tickets/042-squeezelite-client/evidence/E-6.txt
E-7 | PASS | specs/tickets/042-squeezelite-client/evidence/E-7.log
R-1 | PASS | specs/tickets/042-squeezelite-client/evidence/R-1.txt
R-2 | PASS | specs/tickets/042-squeezelite-client/evidence/R-2.log

No check failed. 7 pass, 2 are blocked, 2 are left to a listener.

## Board turn

The image built from c82489c (the commits after it change only this folder) ran
on the board against
`firmware/aka_walkman/components/aka_lyrion/tools/fake_lms.py` on the build
computer. No Lyrion server answered on the network. The fake server was written
from the same reading of the protocol as the player, so a pass shows that the
player works on the board, not that it works with Lyrion.

### Sound reached the output

`underruns=0` alone does not show this, because silence is not counted. The
player's own VU and spectrum screens read the samples on their way to the DAC
(evidence/E-2-meters.log):

- VU: -20 dBFS on both channels (the level of the test tone) in all 8 readings
  while playing: FLAC (twice), after a server restart, MP3, AAC, Ogg Vorbis,
  Opus and WAV.
- VU: empty in both silent controls (unsupported codec; local mode, idle).
- Spectrum: the tallest bar is the band that holds the 441 Hz tone.

Nobody heard it.

### Internal RAM in bytes

| State | Free | Largest block |
|---|---|---|
| Local mode, Wi-Fi never started | 120539 | 47104 |
| Streaming (all six formats) | 41631 to 41923 | 31744 |
| Idle in the mode (playlist over, or stopped) | 73207 | 31744 |
| Back in local mode, Wi-Fi off | 114019 to 114191 | 31744 |

The lowest figures are the lowest of the samples taken (41631 streaming). The
heap's own low-water mark was not read: no console command shows it. With Wi-Fi
already up, the mode and the playing stream take 38452 bytes.

### Also seen

- After a track in an unsupported format, the title reads "Unsupported format"
  but the session state still says playing until the server moves on.
- Board left with the 036 image (fw 45d55b7-dirty), booting, settings as before
  (volume 30, autooff 0, Bluetooth off), queue empty, one saved network, Wi-Fi
  off.

## What only a real server can settle

- E-2 as written (a track started on Lyrion).
- Finding a real Lyrion by itself. The board found the fake one, on this
  computer, with `lyrion_server` empty (evidence/E-5.log).
- Whether Lyrion accepts the player's greeting and picks formats it can play,
  including what it transcodes and how it streams internet radio.
- Whether Lyrion acts on the player's knob and keys (sent as remote keys).
- How Lyrion's volume slider maps to the player's volume, and its "fixed
  volume" setting.
- Titles and artists (Lyrion's JSON interface; not with a password-protected
  server).
- E-3 with a real album, E-4 with a real server, and synchronised groups.
