# Sources used for aka_spotify

No file of another project is in this folder, and none is linked. All of the code
was written for this firmware (GPL-3.0). What it is based on:

| Source | Licence | What came from it |
|---|---|---|
| cspot (https://github.com/feelfreelinux/cspot, as vendored in `p44-cspot`) | GPL-3.0-or-later | How the protocol goes: the messages and their field numbers, the key exchange, the framing, the login blob, the file's counter start value and header length. `aka_sp_shannon.c` is written after its `Shannon.cpp`, and the order of steps follows it. |
| librespot (https://github.com/librespot-org/librespot) | MIT | How a client behaves: the remote control, the handling of errors. From knowledge of the project; no code copied. |
| RFC 2409, group 1 | | The 768-bit prime of `aka_sp_dh.c`. |

cspot's library `bell` has no licence file. None of it was copied or linked.

Nothing was taken from Spotify's own applications: no code, no key, no token, no
client id.

`aka_sp_shannon.c` has no test against values from outside: its host tests only
show that it agrees with itself. Only a connection to a real access point shows
that it is right.

The host tests use OpenSSL. The firmware uses PSA Crypto (mbedTLS), the JPEG
decoder in the chip's ROM (TJpgDec) and the `espressif/mdns` component that
`aka_wifi` brings.
