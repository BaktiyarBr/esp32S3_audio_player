# 045-spotify-connect results

A-1 | PASS | specs/tickets/045-spotify-connect/evidence/A-1.log
A-2 | PASS | specs/tickets/045-spotify-connect/evidence/A-2.log
E-1 | PASS | specs/tickets/045-spotify-connect/evidence/E-1.log
E-2 | PASS | specs/tickets/045-spotify-connect/evidence/board-verdicts.txt
E-3 | HUMAN | needs a Premium account; may give no sound (see below)
E-4 | PASS | specs/tickets/045-spotify-connect/evidence/board-memory.txt
E-5 | PASS | specs/tickets/045-spotify-connect/evidence/E-5.log
E-6 | PASS | specs/tickets/045-spotify-connect/evidence/E-6.log
E-7 | HUMAN | needs a free account
R-1 | PASS | specs/tickets/045-spotify-connect/evidence/R-1.log
R-2 | PASS | specs/tickets/045-spotify-connect/evidence/board-run.log

## The stream cipher has no outside check

The Shannon cipher that frames the connection to the access point is our own C
code. **No test vector or other implementation has ever checked it.** The host
tests use it on both sides, so they would pass with a wrong cipher too. A review
compared it with cspot's source by reading only. Building cspot's cipher to make
vectors was refused by the session's auto mode and was not tried another way.
If it is wrong, the login to a real access point fails.

## You need your own Spotify developer app

To play anything, the user has to create an application at
developer.spotify.com and set `spotify_id` and `spotify_secret` on the player.
**This goes beyond FR-1**, which describes only the login from the Spotify app.
It is needed because the addresses of the audio files are asked for with an
application's own token, and the firmware carries no client id of anyone else's.

## Sound may be refused

Spotify refuses the audio key to unofficial clients for a growing number of
accounts. For such an account the player shows up, logs in and learns track
names, then shows `Spotify refused this account` and stays silent. Nothing here
works around that. No test can say whether a given account is affected.

## What is tested, and against what

The protocol is tested on this computer only, with made-up credentials and keys, against a stand-in
access point and stand-in HTTPS answers written for this ticket (78 test cases,
with AddressSanitizer and UBSan, host crypto by OpenSSL). The stand-in was
written from the same reading of the protocol as the player, so it shows that
the player is consistent and handles bad input, not that Spotify agrees.

## What only a real Premium account can settle

- The login from the Spotify app over the local network.
- The key exchange and login with a real access point, and with it the Shannon
  cipher (see above).
- The remote control (SPIRC over Mercury) with the real app.
- The audio key: it may be refused.
- The file addresses with the user's own developer app (client credentials). It
  is not known whether Spotify answers that request for such an app.
- Download, decryption and sound of a real file; E-3 and E-7.

## On the board

Image built at 92f59f8 with the flag on, app and otadata only. The 036 image is
back and boots; all 50 settings, the mode, Wi-Fi (off) and the version read the
same as before the turn. No account was used and the player never contacted a
server of Spotify: no login was stored, none was accepted.

- E-2: listed by `avahi-browse` 1.2 s after entering the mode, in all three
  entries, and by eval.md's own command. The saved home network stood in for
  AKA_TEST_SSID.
- E-4: measured with the mode on and **nothing playing**.
- R-2: boot ok, one reset, no panic lines.
- Three times into and out of the mode, 40 connections opened and closed each
  time (closed early, half sent, reset), and each time the mode was left with a
  connection open. No crash, no restart.
- Login attempts without credentials run the key exchange, AES-128 and the
  software AES-192 on the chip and are answered 400 (15 or more in the last run).
- Bad requests are refused, a slow client is dropped after 4.7 s, and the mode
  is refused with Bluetooth on.

Internal RAM, bytes (lowest of the samples; status once a second):

| When | Free | Largest block |
|---|---|---|
| Before the mode, Wi-Fi off | 114,263 | 40,960 |
| Before the mode, Wi-Fi joined | 70,895 | 31,744 |
| Idle in the mode | 63,719 to 63,959 | 31,744 |
| During login attempts | 63,719 to 63,923 | 31,744 |
| After leaving (Wi-Fi off again) | 108,751, then 108,619 twice | 31,744 |

The mode takes about 7 KB of internal RAM beyond Wi-Fi and about 386 KB of
PSRAM. No loss from one round to the next after the second. The 5.5 KB that do
not come back after the first round, and the smaller largest block, appear once.

This took three runs. The first and second had failures from the check script,
not the player: it gave up browsing after a second, and its probes ran on past
the end of the mode (leaving also switches Wi-Fi off). Their verdicts are in
`evidence/board-verdicts-run1.txt` and `-run2.txt`.

Left on the board: two settings the 036 image does not know, `spotify_devid`
(empty) and `spotify_vol` (-1).

Not tried on the board: everything that needs a login, so the connection to an
access point, HTTPS, downloads, playback and memory while playing, and the
closing of those connections.

## Choices a user sees

- A developer app of your own is needed: `spotify_id` and `spotify_secret`
  (see above).
- A refused key stops playback with one message; no retry or skip on its own.
- A free account and a revoked login remove the stored login of that user only.
- Another Premium user who logs in replaces the stored login.
- A file you pick on the player wins over Spotify, also over a track that is
  still loading.
- Play in the app stops a playing local file (it does not only pause it) and
  takes the sound back.
- A track handed over paused stops nothing: a local file goes on and keeps the
  screen and the keys. The track loads when you press play.
- After a lost connection a track that was loading is loaded again if the
  connection is back within 60 s.
- Volume from the app rises slowly; a level lowered on the player or by the
  low-battery limit never makes the level restored on leaving louder.
- Bluetooth on: the mode is refused.
- Quality 320, else 160, else 96 kbit/s. No shuffle, repeat or gapless.

## Known gaps

- After you pick a file while a Spotify track is still starting, a Play or a tap
  in the app sent before that start is over is ignored: a second press works.
- A pick made in the instant between the player's last check and its next call
  can still be lost. The window is far below a second.
- A track that starts at a position other than the start may let a moment of its
  beginning be heard. Left as it is: the player has no way to start a source at a
  position, and adding one is outside this ticket.
- The access point is not authenticated (see docs/spotify.md).
- In a build without `CONFIG_AKA_SCROBBLE` the console echoes
  `settings set spotify_secret` in clear (documented; the echo is in another
  component).

## Size

Image 2,818,992 bytes with the flag on, 2,777,776 with it off (+41,216). Static
internal RAM +816 bytes. RAM while playing is not measured.
