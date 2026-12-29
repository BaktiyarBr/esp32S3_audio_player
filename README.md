# aka_walkman — ESP32-S3 Hi-Fi Audio Player

A portable, battery-powered hi-fi audio player built around the **ESP32-S3** and the
**Cirrus Logic CS43131** DAC/headphone amplifier, designed in **KiCad** on a custom PCB.
The firmware is written in C with ESP-IDF v6.1 and its own drivers.

## Features

- **Output:** stereo to a 3.5 mm headphone jack (CS43131 DAC with integrated headphone amp)
- **Files from microSD (FAT32 / exFAT):** FLAC, WAV, AIFF, ALAC, APE, WavPack, MP3, AAC, Ogg Vorbis, Opus, WMA, and DSD (DSF / DFF)
- **Listening:** gapless playback, ReplayGain, parametric EQ, per-headphone profiles, lyrics, podcast and audiobook mode, sleep timer and alarm
- **Library:** tags, cover art, search, playlists, queue and favourites; long lists jump by letter
- **Wi-Fi sources:** AirPlay, DLNA, internet radio, Lyrion Music Server, Snapcast, MPD, and Spotify Connect (unofficial, off by default)
- **USB-C (port J2):** USB sound card, or the SD card as a USB drive
- **Bluetooth LE:** remote control and notifications for an iPhone, and firmware updates. The ESP32-S3 has no Classic Bluetooth, so there is **no audio over Bluetooth**
- **Web interface:** file upload, WebDAV share, settings and updates; scrobbling to Last.fm and ListenBrainz
- **Updates:** signed images, two firmware slots with rollback, and a recovery app
- **Power:** single-cell (1S) Li-ion battery with USB-C charging, a fuel gauge, and a hard power cut when off (LTC2954)
- **Controls:** Nokia 5110 LCD, rotary encoder with push switch, 4× Cherry MX keys (hold play/pause to pick the source)

Network sources run one at a time, as modes you switch between. Some have only
been tested against stand-in servers and senders; see [Status](#status).

## Key components

| Function | Part |
|---|---|
| MCU | ESP32-S3-WROOM-2 (N32R16V: 32 MB flash / 16 MB PSRAM) |
| DAC / headphone amp | CS43131-CNZR |
| 1.8 V logic level translation (I²S / I²C) | TXU0204, PCA9306 |
| Battery charger | BQ25185 |
| Buck-boost 3.3 V rail | TPS63020 |
| 1.8 V LDOs (codec rails) | 3× LP5907MFX-1.8 |
| Fuel gauge | MAX17048G |
| Power on/off controller | LTC2954-1 |
| USB-UART | CP2102N |
| USB ESD | USBLC6-2SC6 |
| Display | Nokia 5110 (PCD8544) |
| Encoder | SIQ-02FVS3 |

Full BOM with LCSC part numbers: [`production/bom.csv`](production/bom.csv).

## Repository layout

```
aka_walkman.kicad_pro      KiCad project
aka_walkman.kicad_sch      Root schematic (MCU, USB, UI, SD card)
power.kicad_sch            Power sheet (charger, buck-boost, LDOs, fuel gauge, on/off)
Audio.kicad_sch            Audio sheet (CS43131, clock, level shifters)
aka_walkman.kicad_pcb      PCB layout
aka_walkman.kicad_dru      Custom design rules
firmware/aka_walkman/      Player firmware (ESP-IDF project)
firmware/recovery/         Recovery app
web-flash/                 Page and script for flashing from a browser
docs/                      Documentation, start at docs/index.md
specs/tickets/             Work tickets, their test results and the board (BOARD.md)
design/lcd/                Screen designs
libs/                      Project symbol / footprint / 3D libraries (easyeda)
datasheets/                Key datasheets
production/                Fabrication outputs (gerbers zip, BOM, CPL, IPC netlist)
```

## Opening the project

1. Open `aka_walkman.kicad_pro` in KiCad 9 or newer.
2. Project-local libraries are referenced from `libs/` via `sym-lib-table` / `fp-lib-table`.

## Manufacturing

Fabrication files in `production/` are generated with the KiCad *Fabrication Toolkit* plugin
(settings in `fabrication-toolkit-options.json`) for JLCPCB-style ordering.

## Building and flashing the firmware

### Build

With ESP-IDF v6.1 installed in `~/lib/esp-idf`, from the project root:

```sh
git submodule update --init     # once: AirPlay receiver
. ~/lib/esp-idf/export.sh       # in every new shell
cd firmware/aka_walkman
idf.py set-target esp32s3       # once per checkout
idf.py build
```

### Flash

Connect USB to port **J5** (the CP2102N serial bridge), not J2, which is the
player's own USB port.

```sh
idf.py -p /dev/ttyUSB0 flash monitor     # Ctrl+] leaves the monitor
```

This keeps the player's settings. The recovery app is a separate project and has
to be flashed once. On a blank board, flash the player first.

```sh
cd ../recovery
idf.py set-target esp32s3       # once
idf.py build
idf.py -p /dev/ttyUSB0 app-flash
```

If flashing fails:

- **No such port:** look for the right number with `ls /dev/ttyUSB*`.
- **Permission denied:** add yourself to the group that owns the port (`uucp` on
  Arch, `dialout` on Debian and Ubuntu), then log in again.
- **The chip does not connect:** hold BOOT (SW5), press reset (SW6), release BOOT
  and try again.

### Other ways to update

- **SD card or web interface:** installs a signed update without a cable; see
  [`docs/ota.md`](docs/ota.md) and [`docs/api.md`](docs/api.md).
- **Browser:** writes one whole image from Chrome or Edge and **erases the player's
  settings**; see [`docs/building.md`](docs/building.md#a-single-image-for-the-browser).

Without a key of your own, the build signs updates with a **test key**. Before you
rely on the player, [use your own](docs/ota.md#your-own-key).

[`docs/building.md`](docs/building.md) also covers installing ESP-IDF, host tests
and formatting. [`docs/index.md`](docs/index.md) lists all the documentation.

## Hidden animation

The firmware hides a small black and white animation on the player's display;
finding it is up to you. It can be made from any GIF. Silhouettes and other
high-contrast clips suit the 84 x 48 display best, Bad Apple for example.

<!-- PICTURE: add a photo or GIF of the animation playing on the player here -->
*(A picture of it playing goes here.)*

To build the firmware with your own GIF, from the project root:

```sh
cd firmware/aka_walkman/components/screens/aka_screen_animation
python3 tools/convert_gif.py /path/to/your.gif local/animation.1bpp   # needs Pillow
cd ../../..                     # back to firmware/aka_walkman
. ~/lib/esp-idf/export.sh       # after converting: ESP-IDF's Python has no Pillow
idf.py reconfigure              # picks up local/
idf.py build
```

Each second of animation takes about 5.3 KB of the app partition. Git ignores
`local/`. Delete that folder and run `idf.py reconfigure` again to get the
built-in animation back.

## Status

Work in progress. The firmware runs on the real board, and most of the planned
features are built. Still open:

- **To build:** multi-room AirPlay (ticket 039) and the new screen design (tickets 054-057).
- **To test with real devices:** the iPhone features (AirPlay, USB audio, Bluetooth
  remote), Lyrion and Snapcast servers, and Spotify playback with a Premium account.
- **Known issue:** as a USB sound card, the player also offers 24-bit at 176.4 and
  192 kHz on Linux, but plays silence at those settings.

Progress is on the [ticket board](specs/tickets/BOARD.md); each ticket's `results.md`
says what was tested and how.

## Licence

The firmware in `firmware/aka_walkman/` and `firmware/recovery/` is **GPL-3.0** (see [`LICENSE`](LICENSE)),
because its AirPlay receiver is built on the GPL project airplay-esp32. That
project also carries an Apple RSA key and FairPlay tables that no licence covers;
read [`docs/airplay.md`](docs/airplay.md) and
[`docs/licensing.md`](docs/licensing.md) before you give the firmware to others.
Third-party code is listed in [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md).
