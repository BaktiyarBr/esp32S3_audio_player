# 043-snapcast-client results

A-1 | PASS | specs/tickets/043-snapcast-client/evidence/A-1.txt
A-2 | PASS | specs/tickets/043-snapcast-client/evidence/A-2.txt
E-1 | PASS | specs/tickets/043-snapcast-client/evidence/E-1.txt
E-2 | BLOCKED | needs the board; scripted in the board turn
E-3 | HUMAN | needs a real Snapcast server with two clients, or one client and a reference speaker
E-4 | HUMAN | stop and start the server during playback and listen; the log lines are also checked in the board turn
E-5 | BLOCKED | needs the board; the CPU figure cannot be read (see below)
E-6 | BLOCKED | `mode list` needs the board; the size half passes, specs/tickets/043-snapcast-client/evidence/E-6.txt
E-7 | BLOCKED | needs the board
R-1 | PASS | specs/tickets/043-snapcast-client/evidence/A-2.txt
R-2 | BLOCKED | needs the board (boot check)

## What the passing checks rest on

No Snapcast server is installed on this computer. The messages in
`tests/host/fixtures/snapcast/` are not recorded from a real one: they are
written by `components/aka_snapcast/tools/fake_snapserver.py` after the
protocol of snapcast v0.31.0.

The same stand-in server also runs against the component's own sources on this
computer (`tools/host_client/proof.sh`, evidence/P-1.txt): connect, mDNS, FLAC
and Opus, sync against the server's clock, volume, mute, server loss, reconnect
and an unknown codec. It says nothing about the board.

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
