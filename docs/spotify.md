# Spotify Connect (optional, unofficial)

The player can show up as a speaker in the Spotify app: you choose what to play
on the phone or computer, and the player fetches and plays it itself.

## Read this first

- **It is unofficial.** It is not made, certified or supported by Spotify. It
  speaks the protocol as open-source clients have worked it out.
- **Spotify Premium is needed.** A free account is refused.
- **It may give no sound.** Spotify has begun to refuse the key that opens the
  audio to unofficial clients, for a growing number of accounts. For such an
  account the player still appears in the app, logs in and learns the names of
  tracks, but shows `Spotify refused this account` and plays nothing. Nothing in
  this firmware works around that.
- **It may stop working** at any time, for everyone, when Spotify changes its
  service.
- **Use it at your own risk.** Unofficial clients are not covered by Spotify's
  terms of use, and using one is at the account holder's own risk, the account
  included.

## What it needs

- A build with `CONFIG_AKA_SPOTIFY=y` (`idf.py menuconfig`). It is off by
  default, and then none of it is in the firmware.
- Wi-Fi, set up as usual, and a phone or computer with the Spotify app on the
  same network.
- A developer application of your own, for the addresses of the audio files:
  create one at <https://developer.spotify.com/dashboard> and give the player its
  client id and client secret.
- Bluetooth off: there is not enough internal memory for both.

## Setting it up

1. On the console:

   ```
   settings set spotify_id <client id>
   settings set spotify_secret <client secret>
   ```

   Both are secrets: they show as `***`. (The console leaves them out of its echo
   only in a build that has scrobbling, `CONFIG_AKA_SCROBBLE`, which is on by
   default.) `POST /api/settings` of the web interface sets them as well.
2. Start the mode: `mode set netclient:spotify`.
3. In the Spotify app, open the list of devices and choose `aka_walkman`.

The app then hands the player a login of its own. The player keeps it in its
flash (never your Spotify password, which it does not see) and uses it again the
next time. `spotify status` shows where things stand, `spotify forget` removes
the login, and a factory reset removes it as well.

## What works

- Play, pause, next, previous, seek and volume, from the app and from the
  player's keys.
- Title, artist, album and cover on the display.
- A file that you start on the player takes over, and the app is told.
  Pressing play in the app stops that file and takes the sound back.
  Moving the playback to the player while it is paused leaves your file playing.
- Ogg Vorbis at up to 320 kbit/s.

Not there: shuffle and repeat, gapless playback, offline listening, Spotify Free.

The volume never jumps up: what the app asks to be quieter is quieter at once,
what it asks to be louder rises slowly and only while there is sound. When the
mode is left, your own volume is back.

## Messages

| On the display | What it means |
|---|---|
| `Spotify refused this account` | Spotify did not give a key that opens the audio. |
| `spotify: premium required` | The account is not a Premium one; the login was removed. |
| `Spotify: log in again` | The stored login no longer holds and was removed. Choose the player in the app again. |
| `Spotify: set spotify_id and spotify_secret` | See "Setting it up". |
| `Spotify: app key refused` | Spotify did not accept your client id and secret for this request. |
| `Spotify: turn Bluetooth off` | As it says. |

## Privacy and security

- While the mode is on, anyone on your network can see the player and can log it
  in with their own account, as with any Connect speaker. If that login is
  accepted it takes the place of yours; if it is refused, yours stays stored.
- The connection to Spotify's access point is encrypted but the server is **not
  authenticated**: the protocol offers nothing to check it against without a key
  taken from Spotify's own app, which this firmware does not contain. Someone who
  controls your network could pose as the server and learn the stored login. The
  web requests (HTTPS) are checked against the usual certificates.
