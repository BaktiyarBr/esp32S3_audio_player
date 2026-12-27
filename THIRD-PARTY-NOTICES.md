# Third-party notices

Third-party work that this repository builds on. Entries are added by the
component that brings it in (ticket 052 completes the list).

## squeezelite (`firmware/aka_walkman/components/aka_lyrion/`)

- Project: https://github.com/ralph-irving/squeezelite
- Commit: `b02a9ac77794c9914fa2b70caa98010e9f23cc2d`
- Copyright: (c) Adrian Smith 2012-2015, Ralph Irving 2015-2026
- Licence: GNU General Public License, version 3 or (at your option) any later
  version. https://www.gnu.org/licenses/gpl-3.0.html

No upstream source file is copied or built. `aka_lyrion` is our own
implementation of the SlimProto protocol that follows squeezelite's
`slimproto.h` and `slimproto.c` for the layout and order of messages, and takes
the remote-control key codes from `ir.c`. No codec of squeezelite's is used: the
decoders are this project's own components.

## Snapcast (protocol reference)

`firmware/aka_walkman/components/aka_snapcast` is a client of its own, written
after the protocol of Snapcast. No Snapcast code is copied or linked. What it
was written after:

- Project: https://github.com/badaix/snapcast
- Version: v0.31.0, commit `cf2be07155b850fd3d660416164970688179ce5c`
- Licence: GPL-3.0
- Copyright: Johannes Pohl and contributors
- Read: `doc/binary_protocol.md`, the client, the encoders and the message types

## Libraries the Snapcast client decodes with

It adds no library. It uses the FLAC decoder of `aka_codec_flac` and libopus as
`aka_codec_vorbis` builds it; see that component's `VENDORED.md`. FLAC and Opus
are open formats, and no closed codec is used.
