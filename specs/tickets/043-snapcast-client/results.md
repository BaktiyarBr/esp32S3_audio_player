# 043-snapcast-client results

A-1 | PASS | specs/tickets/043-snapcast-client/evidence/A-1.txt
A-2 | PASS | specs/tickets/043-snapcast-client/evidence/A-2.txt
E-1 | PASS | specs/tickets/043-snapcast-client/evidence/E-1.txt (server messages written after the protocol description, not captured from a server)
E-2 | BLOCKED | no Snapcast server (AKA_TEST_SNAP). Against the fake server on the board it passed: connected, FLAC, Opus and PCM played, 10 statistics lines in 10 minutes all underruns=0 (specs/tickets/043-snapcast-client/evidence/board-stream.log)
E-3 | HUMAN | nobody listened. Log only: the client's own error against the server's clock was at most 2.6 ms over 10 minutes (specs/tickets/043-snapcast-client/evidence/board-stream.log)
E-4 | HUMAN | nobody listened. Log only, one server stop: "server lost" logged, connected again 6.8 s after the server was back, signal on the meters again (specs/tickets/043-snapcast-client/evidence/board-server.log)
E-5 | BLOCKED | the CPU limit cannot be read: status shows no CPU figure. Memory limits are met: internal 46316 (limit 102400), PSRAM 571220 (limit 2097152), not returned 5988/228 (limits 8192/65536) (specs/tickets/043-snapcast-client/evidence/board-memory-idle.log)
E-6 | PASS | specs/tickets/043-snapcast-client/evidence/E-6.txt
E-7 | PASS | specs/tickets/043-snapcast-client/evidence/board-noserver.log
R-1 | PASS | specs/tickets/043-snapcast-client/evidence/A-2.txt
R-2 | PASS | specs/tickets/043-snapcast-client/evidence/board-noserver.log

No check failed. 7 pass, 2 are blocked, 2 are left to a listener.

## Board turn

The images built from 871a9e0 (the commits after it change only this folder) ran
on the board against
`firmware/aka_walkman/components/aka_snapcast/tools/fake_snapserver.py` on the
build computer. No Snapcast server answered on the network. The fake server was
written from the same reading of the protocol as the player, so a pass shows
that the player works on the board, not that it works with snapserver.

Verdicts of every board step: evidence/board-verdicts.txt.

### Sound reached the output

`underruns=0` alone does not show this, because silence is not counted. The
player's VU screen reads the samples on their way to the DAC
(evidence/board-meters.log; board-stream-lcd1.png to lcd9.png, in that order):

- Both channels at the level of the test tone (27 of 72 pixels, about -30 dBFS)
  while playing: FLAC (at the start, after unmuting, after 9.5 minutes), Opus,
  PCM and after the server came back.
- Empty in all three silent controls: muted on the player, muted by the server,
  server gone.

Nobody heard it.

### Volume and mute

A volume set on the player reached the server, a volume set by the server
reached the player, and both kinds of mute silenced the output.

### Internal RAM in bytes

| State | Free | Largest block |
|---|---|---|
| local, Wi-Fi off | 120779 | 47104 |
| idle in the mode, no server | 74463 | 31744 |
| local, Wi-Fi up | 80843 | 31744 |
| streaming, lowest of the samples | 42771 | 31744 |

The samples are `status` answers about a minute apart, not the heap's own
low-water mark. PSRAM in use for the mode: about 0.56 MB.

Underruns: 0 in every `audio` and statistics line.

### Seen on the way

- The first statistics line after connecting showed an error of 2.6 ms with the
  correction at its limit of 200 ppm; the later ones about 0.3 ms at 31 ppm.
- While the server is away the log says `ERR no server: none found, set
  snapcast_server` once, then the client keeps trying.
- Leaving the mode takes Wi-Fi down, also after `wifi connect`.

## What the passing host checks rest on

No Snapcast server is installed on this computer. The messages in
`tests/host/fixtures/snapcast/` are not recorded from a real one: they are
written by `components/aka_snapcast/tools/fake_snapserver.py` after the
protocol of snapcast v0.31.0.

The same stand-in server also runs against the component's own sources on this
computer (`tools/host_client/proof.sh`, evidence/P-1.txt): connect, mDNS, FLAC
and Opus, sync against the server's clock, volume, mute, server loss, reconnect
and an unknown codec.

## What only a real server can settle

- That its hello, settings, codec headers and time answers are read as written
  here, for PCM, FLAC and Opus.
- That the stream's name is found through its control port.
- Sync by ear against another client (E-3), and how its `bufferMs` and
  `latency` settings come out.
- Its volume control next to the player's own (both directions).

## Not checkable as the ticket words it

E-5 asks for the CPU use "shown by `status`". The `status` command shows the
task count and the free memory, no CPU use, and the build has FreeRTOS run time
statistics off. NFR-1 therefore has no measurement.

## Left open after three review rounds (all low)

- The mDNS component can assert if Wi-Fi is taken down exactly as one of the
  client's searches ends: between the client's check and its two calls when the
  link drops, or on `wifi off` / forgetting the network. Closing it needs a
  change in `aka_wifi`, which this ticket does not touch.
- A volume that a server turned up is saved like any other. Leaving the mode
  takes it back; switching off while in the mode does not. The safe start level
  for headphones (-30 dB) still caps it at the next start.
