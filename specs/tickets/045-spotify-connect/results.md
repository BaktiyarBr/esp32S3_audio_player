# 045-spotify-connect results

A-1 | PASS | specs/tickets/045-spotify-connect/evidence/A-1.log
A-2 | PASS | specs/tickets/045-spotify-connect/evidence/A-2.log
E-1 | PASS | specs/tickets/045-spotify-connect/evidence/E-1.log
E-2 | NOT RUN | board check, waiting for a board turn
E-3 | HUMAN | needs a Premium account; may give no sound (see below)
E-4 | NOT RUN | board check, waiting for a board turn
E-5 | PASS | specs/tickets/045-spotify-connect/evidence/E-5.log
E-6 | PASS | specs/tickets/045-spotify-connect/evidence/E-6.log
E-7 | HUMAN | needs a free account
R-1 | PASS | specs/tickets/045-spotify-connect/evidence/R-1.log
R-2 | NOT RUN | board check (boot), waiting for a board turn

## Sound may be refused

Spotify refuses the audio key to unofficial clients for a growing number of
accounts. For such an account the player shows up, logs in and learns track
names, then shows `Spotify refused this account` and stays silent. Nothing here
works around that. No test can say whether a given account is affected.

## What is tested, and against what

On this computer only, with made-up credentials and keys, against a stand-in
access point and stand-in HTTPS answers written for this ticket (66 test cases,
with AddressSanitizer and UBSan, host crypto by OpenSSL). The stand-in was
written from the same reading of the protocol as the player, so it shows that
the player is consistent and handles bad input, not that Spotify agrees.

## What only a real Premium account can settle

- The login from the Spotify app over the local network.
- The key exchange and login with a real access point. The Shannon stream cipher
  is our own C code and has **no outside test vector**. A review found it matches
  cspot's by reading. Building cspot's cipher to make vectors was refused by the
  session's auto mode and was not tried another way.
- The remote control (SPIRC over Mercury) with the real app.
- The audio key: it may be refused.
- The file addresses with the user's own developer app (client credentials). It
  is not known whether Spotify answers that request for such an app.
- Download, decryption and sound of a real file; E-3 and E-7.

## Not tried on the board

Advertising (E-2), memory (E-4), boot (R-2), the refusal with Bluetooth on, and
the crypto on the chip, including AES-192, which this chip does in software.

## Choices a user sees

- A developer app of your own is needed: `spotify_id` and `spotify_secret`.
- A refused key stops playback with one message; no retry or skip on its own.
- A free account and a revoked login remove the stored login of that user only.
- Another Premium user who logs in replaces the stored login.
- A file started on the player takes over from Spotify.
- A track handed over paused is loaded when you press play.
- After a lost connection a track that was loading is loaded again if the
  connection is back within 60 s.
- Volume from the app rises slowly; a level lowered on the player or by the
  low-battery limit never makes the level restored on leaving louder.
- Bluetooth on: the mode is refused.
- Quality 320, else 160, else 96 kbit/s. No shuffle, repeat or gapless.

## Known gaps

- A file picked within seconds after Play in the app, while the track is still
  being fetched, is replaced by the Spotify track.
- After a local file paused Spotify, pressing Play in the app and picking another
  file while the track loads does the same.
- A track that starts at a position other than the start may let a moment of its
  beginning be heard.
- The access point is not authenticated (see docs/spotify.md).
- In a build without `CONFIG_AKA_SCROBBLE` the console echoes
  `settings set spotify_secret` in clear (documented; the echo is in another
  component).

## Size

Image 2,818,544 bytes with the flag on, 2,777,776 with it off (+40,768). Static
internal RAM +816 bytes. RAM while streaming is not measured; task stacks and
large buffers are in PSRAM, so it is expected to be close to an HTTPS stream.
