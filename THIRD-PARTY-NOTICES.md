# Third-party notices

Software of others that the firmware is built from or after. Code vendored in a
component is also described next to it.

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
