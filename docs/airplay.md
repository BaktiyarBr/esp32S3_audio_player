# AirPlay receiver

Mode `airplay` makes the player an AirPlay speaker on the Wi-Fi network. It is
component `aka_airplay`, built on airplay-esp32 (commit `35be6fc`, GPL-3.0-or-later).

## Upstream, pinned

| | |
|---|---|
| Project | airplay-esp32, <https://github.com/rbouteiller/airplay-esp32> |
| Commit | `35be6fcb58f7224a50b9f8500482fa8a2a989307` (release v0.3.0) |
| How | git submodule `firmware/aka_walkman/third_party/airplay-esp32` |

The submodule is outside `components/` so that the build picks up nothing from it
by itself (its `sdkconfig.defaults`, components and project files are not used).
Nothing in it is changed.

A fresh clone needs the submodule. The build fetches it if it is missing (network
needed once); by hand:

    git submodule update --init

## Licences

airplay-esp32 is **GPL-3.0-or-later** (`LICENSE` in the submodule), with an
additional permission under GPL section 7 (`LICENSE-EXCEPTION`): its copyright
holders allow linking it with Espressif's closed binary components, such as the
Wi-Fi, Bluetooth and radio libraries of ESP-IDF. The permission covers their
code only. With it the firmware is **GPL-3.0**: the repository root has the
`LICENSE`. Upstream's `THIRD-PARTY-NOTICES.md` stays in the submodule.

Two things in upstream are **not** covered by the GPL or by any licence, as its
`THIRD-PARTY-NOTICES.md` says, and both are part of this firmware:

- the AirPlay RSA key (`main/rtsp/rtsp_rsa.c`);
- the FairPlay handshake response tables (`main/rtsp/rtsp_fairplay.c`).

They come from Apple's implementation and are there to speak the protocol. Think
about this before you give the firmware to others.

Also in the image: audio-resampler (BSD-3-Clause, inside the submodule),
libsodium (ISC) and Espressif's mdns (Apache-2.0) from the component manager,
FAAD2 (GPL-2.0-or-later, "Code from FAAD2 is copyright (c) Nero AG,
www.nero.com") and Apple's ALAC decoder (Apache-2.0) from `aka_codec_aac`.
Upstream's closed `esp_audio_codec` is not used and not downloaded.

## What is upstream and what is ours

Upstream: AirPlay 2 pairing (HAP) and RTSP, the RTP receivers (realtime and
buffered), the jitter buffer and playout timing, PTP and NTP clocks, DACP remote
commands, mDNS advertising.

Ours, in `components/aka_airplay/`:

| File | Part |
|---|---|
| `aka_ap_mode.c` | the mode and its settings |
| `aka_ap_ctrl.c` | start, stop, network, what the sender and the keys ask for |
| `aka_ap_output.c` | from the jitter buffer into `aka_audio` |
| `aka_ap_decoder.c` | upstream's decoder interface over the player's ALAC and AAC decoders |
| `aka_ap_session.c` | the now-playing screen: title, artist, album, cover, keys |
| `aka_ap_volume.c` | the sender's slider and the player's volume |
| `aka_ap_resample.c` | setting `airplay_48k` |
| `aka_ap_glue.c` | the rest of what upstream expects from its own project |
| `aka_ap_wrap.c` | two linker wraps: the player's output open, the saved volume |
| `aka_ap_port.c` | upstream's memory and task stacks in PSRAM |

Three upstream files are compiled from a patched copy in the build folder
(`patches/`): they gain functions to free everything again, the cover and the
"unsupported" report. If upstream changes there, the build stops with
"does not apply".

Upstream's sources are compiled with its warnings off and with only warnings and
errors in the log, because its other lines name addresses of the home network.

## Settings and log

| Setting | Default | |
|---|---|---|
| `device_name` | `aka_walkman` | the name on the iPhone; applies when the mode next starts |
| `airplay_48k` | `off` | resample 44.1 kHz to 48 kHz |

Both are set on the console (`set airplay_48k on`); they have no menu rows.

Log tag `airplay`: `advertised`, `stream start rate=<hz>`,
`stats underruns=<n> buffer_ms=<n> peak=<n>` (every 10 s, at pause and at the end;
`peak` is the loudest sample written since the last one, 0 to 32768),
`network lost`, `network back`, `unsupported <what>`, `sender gone`, and on
leaving `task stack free=<bytes>`.

## How it behaves

- **Volume.** For 3 s after a sender connects or starts to play it can only turn
  the volume down. After that, down is at once and up takes 20 steps a second. A
  sender that is not sounding (not yet playing, paused, muted) can only turn it
  down, and one whose place a local file took cannot change it. A change on the
  player wins. A sender's louder level is never saved; it ends when the sender
  goes, when a local file starts and when the mode is left, each back to the
  player's own.
- **Keys.** Play/pause, next and previous are sent to the sender if it takes
  remote commands. If it takes none, play/pause mutes on the player only, and
  next and previous do nothing.
- **Local files.** Starting a file while a sender streams wins: the output is
  handed over and the sender is told to pause, or is silenced. It takes the
  output back when it is paused for 3 s or more and then plays again (a shorter
  pause is taken for a change of track).
- **Formats.** ALAC and AAC-LC, at 16 bit out. AAC-ELD and Opus (screen
  mirroring, calls) are reported as unsupported and stay silent.
- **Senders on a computer.** pyatv 0.18 cannot play to it. Over AirPlay 2
  it sends raw PCM, reported as an unsupported codec, and it times by NTP, which
  upstream's AirPlay 2 setup does not read (only PTP, as Apple devices use). Over
  AirPlay 1 it sends L16, which upstream's setup takes for ALAC. No Apple sender
  has been tried yet. A pyatv changed to send ALAC and to read its clock again
  does play: almost 4 minutes on the board without an underrun.
- **Late senders.** A sender's sync packets say at which time each part of the
  audio plays. If they say times already past when the audio arrives (more than
  about 1.2 s behind), there is nothing to play: the stream stays silent, shown
  as playing. pyatv does this over AirPlay 1 when the replies to its requests
  are slow, because it reads its clock once, before sending them.
- **Name.** `walkman.local` stays the player's host name.
- **Multi-room** is not built (ticket 039).

## Memory

Stacks, buffers and static data are in PSRAM. In internal RAM are about 1.5 KB of
static data (mostly libsodium) and, while the mode runs, task control blocks,
queues and locks. Measured figures belong to the ticket's results. The mode is
refused if less than 36 KB of internal RAM is free. It does not run with
Bluetooth on, as a stream would leave 12 KB free: it refuses to start, and
turning Bluetooth on while it runs goes back to the local player. (During a
stream Bluetooth does not turn on at all: it asks for 64 KB free.)

## Updating upstream

1. Check out the new commit in the submodule and read what changed, `main/`,
   `LICENSE` and `LICENSE-EXCEPTION` included.
2. Build. Redo the patches that do not apply, and check the list of sources in
   `CMakeLists.txt` against upstream's.
3. Change the commit in this file.

## Checks on the host

`components/aka_airplay/host_tests/`: the volume rules, the resampler (1 kHz
sine, THD+N below -80 dB) and the decoder over real ALAC and AAC streams.
