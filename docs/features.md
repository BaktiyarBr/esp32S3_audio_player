# aka_walkman — Feature List

Portable hi-fi audio player: ESP32-S3-WROOM-2 (32 MB flash / 16 MB PSRAM) + CS43131 DAC/headphone amp.
This file lists features only. No status, no tickets — break down later.

## Hardware-limit notes (read first)

- **iPhone:** CarPlay is out, but section 13 lists ways to connect an iPhone without Classic BT (AirPlay over Wi-Fi, USB-C audio, BLE media control).
These affect what "supported" can mean:

- **Bluetooth Classic absent.** ESP32-S3 is BLE 5 only. A2DP (source or sink), AVRCP-over-classic and
  HFP need Classic BT. Bluetooth audio features below are therefore *conditional* on one of:
  an added Classic-BT-capable module (e.g. ESP32 original / BT audio module over I²S/UART),
  or LE Audio (LC3) support maturing in ESP-IDF plus compatible earphones.
- **CarPlay not possible.** Apple CarPlay needs an Apple MFi authentication chip and a licensed
  stack. Closest feasible: act as a Bluetooth source/sink to a car (A2DP + AVRCP), not CarPlay.
- **MQA** is proprietary and licensed; no open decoder. Best effort = play the file as its
  underlying lossless stream (core decode only, no unfold/render).
- **USB audio:** per the netlist the S3 USB pins (IO19/IO20) go to USB-C port J2, and the CP2102N has its own
  port J5. J2 is wired for the device role only and has no 5 V output, so USB host (playing to USB earphones or a USB DAC) is out of scope.

## 1. Audio playback

- Stereo output via CS43131 DAC to 3.5 mm headphone jack
- PCM up to 32-bit / 384 kHz where the codec allows; sample-rate switching with correct
  24.576 MHz / 22.5792 MHz clock selection
- DSD playback over DoP (DSD64/128); the DAC's native DSD pins are not connected
- Hardware volume control (CS43131 digital volume), log-scaled curve
- Gain / output mode selection (headphone impedance profiles, line-out level)
- Click/pop suppression on play, pause, track change, sample-rate change, power on/off
- Gapless playback between consecutive tracks (same and differing sample rates)
- Parametric EQ and preset EQ
- ReplayGain (track / album)
- Sleep timer

## 2. Supported formats (goal: everything the board can decode)

- Lossless: FLAC, WAV/PCM, ALAC, APE (Monkey's Audio), WavPack, AIFF
- Lossy: MP3, AAC (LC/HE), Ogg Vorbis, Opus, WMA (best effort)
- DSD: DSF, DFF
- Containers: M4A/MP4, OGG, MKA
- MQA files: best-effort core decode (see notes)
- Playlists: M3U/M3U8, PLS, CUE sheets (single-file albums)
- Embedded tags: ID3v1/v2, Vorbis comments, APE tags, MP4 atoms
- Embedded and folder cover art (JPEG/PNG, downscaled for the 84×48 LCD)

## 3. Audio sources

- microSD card (FAT32 / exFAT, large libraries)
- Bluetooth receive (phone/computer streams to the player, player acts as DAC) — see notes
- Bluetooth transmit (player streams to BT earphones / car) — see notes
- USB audio out: player as USB sound card (DAC) for a PC/phone
- USB audio host: play to wired USB-C earphones/DACs — see notes
- Source switching from UI without reboot

## 4. Bluetooth

- Audio source role (A2DP source) to headphones/earbuds, SBC baseline, AAC/LDAC/aptX where licensing and hardware allow
- Audio sink role (A2DP sink) for phone/car streaming
- Switchable role (source / sink) from settings
- AVRCP: remote control and metadata (title/artist/album) to car stereos and earphone buttons
- Pairing manager: pair, forget, auto-reconnect to last device, multiple stored devices
- Latency/quality mode selection
- Car integration via A2DP/AVRCP (not CarPlay)

## 5. Library and navigation

- Browse by folder, artist, album, genre, track
- Background library indexing with cached database on SD (fast boot on large libraries)
- Search
- Queue management: play next, add to queue, shuffle, repeat (off/one/all)
- Playlists: create, edit, save on-device
- Now-playing screen: title/artist/album, elapsed/total time, bitrate, sample rate, bit depth, format, cover art
- Favorites

## 6. User interface and controls

- Nokia 5110 (PCD8544) LCD UI with backlight control and timeout
- Rotary encoder: volume / scroll, push = select
- 4× Cherry MX keys: play/pause, next, previous, menu/back (configurable), laid out as below
- Source picker: hold the bottom left key (play/pause) for 0.7 s, on every screen; this is also the way out of USB storage and USB audio. "Sources" in the menu opens it too
- The two tactile buttons are not controls: SW5 (BOOT) is only for flashing and does nothing in use, SW6 is the chip reset
- Button lock: hold the bottom right key (menu/back)
- Long-press and double-press actions
- Menu system: settings, library, sources, bluetooth, system info
- Battery, charge, and connection status icons
- Power-on splash and boot progress

The MX keys, with the display upright:

| Place | Switch | Function | Hold function |
|---|---|---|---|
| top left | SW3 | previous | repeats (scrolls up in lists); previous chapter in a spoken file |
| top right | SW4 | next | repeats (scrolls down in lists); next chapter in a spoken file |
| bottom left | SW1 | play/pause (on release) | opens the source picker; held while switching on: starts the recovery app |
| bottom right | SW2 | menu/back | locks and unlocks the buttons |

## 7. Power and battery

- Encoder knob is also the power button: press to switch on, hold 3 s to switch off; hard power cut (LTC2954)
- USB-C charging of 1S Li-ion (BQ25185); charge state inferred from the fuel gauge
- Battery percentage and time-remaining via MAX17048 fuel gauge
- Low-battery warning and graceful shutdown (save state, unmount SD)
- Power-saving: display off/dim, CPU frequency scaling, light sleep when paused
- Charge-while-playing
- Rail control: CS43131 1.8 V rails enabled only when needed

## 8. Settings and persistence

- Resume last track and position after power cycle
- Persist volume, EQ, source, BT pairings, UI settings in NVS
- Factory reset
- Language / display options (contrast, backlight timeout)
- Date/time (RTC-free; optional set via BT/USB)

## 9. Connectivity and storage over USB

- USB mass storage: expose the microSD to a PC for copying music
- USB serial console / logging (CP2102N)
- Safe SD eject when MSC active (player pauses library use)

## 10. Firmware update and bootloader

- Dual-slot OTA partitions with rollback on failed boot
- Update from SD card: drop signed firmware image on card, bootloader detects and flashes
- Update over Bluetooth (BLE DFU from phone app)
- Update over USB (DFU / serial flashing via CP2102N)
- Firmware image signature verification and version check
- Update progress on LCD; never brick on power loss mid-update
- Secure boot / flash encryption (optional, off by default)

## 11. System and diagnostics

- Boot-time self-test: SD, codec, fuel gauge, charger, display
- System info screen: firmware version, free space, battery health, codec state
- Crash log to SD
- Watchdog and automatic recovery from codec/I²S faults
- Build-time feature flags for optional codecs and sources (flash/RAM budget)

## 12. Display UI design (Nokia 5110, 84×48 mono, kept)

Display stays PCD8544 84×48, 1-bit. The screens come in two looks, after the mock-up in
`design/lcd/`; `node design/lcd/render.js <tape|type> <screen>` prints one as text.

### The two looks

| | Cassette (default) | Loud type |
|---|---|---|
| Idea | The screen is the tape | The words fill the screen |
| Now playing | Reels turn and tape moves from the left pack to the right, so the packs show how far the track is | The title fills the screen, each letter is a level bar, and the screen turns dark from left to right as the track plays; the bottom line takes turns between artist and format |
| Lists | Spines on a shelf, the chosen one large | The chosen row swells; its neighbours stay small |
| Jump by letter | The letter on a framed card | The letter, white on black |

Menus, messages, questions, progress, text entry and toasts have both forms. The screens say what
they show and one kit draws it in the chosen look (`aka_look.h`, see [api.md](api.md)).

### Settings

In the Settings menu:

- **Look:** Cassette or Loud type.
- **Motion:** Auto, On or Off. Auto moves pictures (reels, level letters, sliding rows) while the
  backlight is on or dimmed; Off draws only what changed, and the sound is not analysed.

### Lists

- The knob moves row by row; previous and next do the same, and repeat when held.
- **Jump by letter:** in artists, albums, tracks and genres with 12 or more entries, four clicks
  within 250 ms in one direction show a large letter. Each further click goes to the next or
  previous letter that the list has, and stays at the first and last one. 0.6 s without a click,
  or a push, ends it with the first entry of that letter chosen, not opened.
- Accented letters count as their base letter, Cyrillic letters have their own, and digits,
  signs and other scripts are `#`. "The " before an artist or album does not count. The tracks
  list is ordered by album, so it jumps by the albums' letters.
- Folders, queue, playlists and search results have no letter mode.

### Other screens

- Boot splash: name and firmware version
- Spectrum and VU meter screen
- Source picker: SD, AirPlay, USB, streaming clients
- Bluetooth pairing list and pairing PIN
- Low-battery warning and charging screen
- Firmware update progress
- Errors (no SD card, DAC fault, failed update) with text codes
- Lock notice while the buttons are locked

### Hardware notes

- 84×48 gives no room for fine fonts: keep strings short, ASCII + small custom CJK/Cyrillic set via font subsetting
- Cover art and animation limited by 1-bit; use Floyd–Steinberg or ordered dithering at import
- PCD8544 SPI refresh up to ~4 MHz: full-frame redraw ~1 ms, fine for 30 fps

### Enclosure

- Pocket size ~ 90×60×15 mm, matte black or silver shell, window over LCD
- Cherry MX keys on front face, knurled encoder knob on side/top

## 13. iPhone integration (CarPlay not possible)

Works around the missing Classic Bluetooth: uses Wi-Fi, USB-C and BLE, which the S3 has.

**Reference design:** [oshwhub bilezhou/project_ubvrsqyi](https://oshwhub.com/bilezhou/project_ubvrsqyi) —
ESP32-S3 + CS43131 + TXU0204 + PCA9306 + 24.576 MHz clock (same core as this board). It is an iPhone
audio sink over **Wi-Fi AirPlay**, plus DLNA/UPnP and USB audio class, not Bluetooth A2DP.
Path: phone → Wi-Fi → ESP32-S3 → I²S → CS43131 → 3.5 mm. Its firmware is adapted from
[rbouteiller/airplay-esp32](https://github.com/rbouteiller/airplay-esp32) (**GPL-3.0**, commercial use allowed if
our source is released under GPL too; the oshwhub page's "non-commercial" claim is wrong, but that
page's own board files are CC BY-NC-SA 4.0). Target for this player: same sink behaviour, as the primary iPhone path.

- **DLNA/UPnP renderer:** player appears as a media renderer for other apps/devices on the LAN.
- **Fixed output format at first:** 44.1 kHz / 16-bit stereo like the reference, then extend to hi-res.

- **AirPlay receiver (AirPlay 1 / RAOP over Wi-Fi):** player shows up as a speaker in iPhone
  Control Center; iPhone streams audio, player decodes and sends it to the CS43131. Metadata
  (title/artist/cover art) and volume sync shown on the LCD. Works for any iPhone app.
- **USB audio DAC mode:** iPhone 15+ (USB-C) outputs digital audio straight to the player over USB;
  player enumerates as USB Audio Class 2 device. Older iPhones via Lightning to USB camera adapter.
  Needs S3 USB-OTG pins on the USB-C connector (check schematic).
- **BLE media remote (Apple Media Service, AMS):** player pairs with iPhone over BLE and shows
  now-playing info for the iPhone's current audio, with play/pause/next/previous/volume from the
  player's keys and encoder. Control and metadata only, no audio.
- **BLE notifications (Apple Notification Center Service, ANCS):** optional incoming call/message
  alert shown on the LCD.
- **Wi-Fi file transfer:** SMB/WebDAV or web page on the player so iPhone Files app (or a
  Shortcut) can copy music to the SD card; mDNS name `walkman.local`.
- **Wi-Fi provisioning and settings from iPhone:** BLE or web page, no app needed.
- **OTA update from iPhone:** BLE DFU or upload through the web page (ties into section 10).
- **Optional companion iOS app:** library sync, EQ editor, firmware update. Not required for the above.

Limits:

- True A2DP to/from iPhone still needs a Classic BT module; AirPlay and USB cover the use case without one.
- AirPlay 2 (multi-room, encrypted) is closed; AirPlay 1 (RAOP) is the practical target.
- MFi/CarPlay is off the table; a car is reachable only by USB audio or Bluetooth A2DP (if a BT module is added).

## 14. Comparison with rbouteiller/airplay-esp32, and further ideas

Source: repo README and LICENSE only. Source code, the docs site, LICENSE-EXCEPTION and
THIRD-PARTY-NOTICES were not read, so details below are from the README.

### It has, we do not (yet)

- **AirPlay 2** (native in Control Center, Siri/calls streaming), not just AirPlay 1
- **Multi-room synchronised playback** using PTP timing
- **ALAC and AAC live-stream decoding** via Espressif `esp_audio_codec` (closed binary, Espressif chips only; allowed by its LICENSE-EXCEPTION)
- **Wired Ethernet** (W5500) with automatic Wi-Fi failover
- **Web configuration UI** (Wi-Fi, device name, settings) served from SPIFFS
- **OTA over Wi-Fi** from that web UI; USB only for first flash
- **44.1 → 48 kHz sinc resampler** option
- **OLED / 320×170 TFT** now-playing metadata
- Build setup: PlatformIO, CI workflows, clang-format/tidy, tests, browser flashing, docs site

### We have, it does not

- Local library: microSD, tags, cover art, playlists, gapless, EQ, CUE
- Hi-res and DSD through CS43131, many formats beyond ALAC/AAC
- Battery, charger, fuel gauge, hard power-off; portable use
- Rotary encoder, Cherry keys, hardware UI
- USB audio and mass storage; Bluetooth source/sink if a module is added

### Notes from the comparison

- Its Bluetooth A2DP is "ESP32 boards only"; the S3 path has none, same as ours.
- Targets ESP-IDF v6.1+; check against our planned IDF version.
- Limits it states: audio only, one speaker per board, needs a decent Wi-Fi signal, may break with future iOS/macOS.
- Reuse path: GPL-3.0 means our firmware also becomes GPL if we link or fork it.

### Added features to adopt

- AirPlay 2 receiver with PTP multi-room sync (fork or port the component)
- Wi-Fi web UI for setup, library upload, EQ and OTA (shared with section 10)
- Ethernet is skipped (portable device)
- Wi-Fi failover between saved networks, hotspot fallback (AP mode) for first setup
- Optional 48 kHz resampling for AirPlay path; native-rate output when possible

### Other ideas that fit this project

- Spotify Connect (open-source `cspot`, needs Premium; ESP32 builds exist)
- Internet radio (HTTP/ICY streams, station list on SD)
- Squeezelite / Lyrion Music Server client (philippe44's `squeezelite-esp32`)
- Snapcast client for whole-home sync
- MPD client mode for a home music server
- Scrobbling (Last.fm / ListenBrainz) when Wi-Fi is available
- Podcast and audiobook mode: remembered positions, speed control, chapter marks
- Lyrics display (.lrc files) on the LCD
- NTP time sync, alarm clock, sleep timer fade-out
- Headphone detect and impedance-based gain auto-select
- Per-headphone EQ profiles (AutoEq-style presets)
- Line-out / USB DAC passthrough mode for a desktop

## 15. Network, streaming and extra features (all items from section 14 adopted)

### Wi-Fi streaming receivers

- AirPlay 2 receiver: Control Center speaker, Siri/call audio, metadata and cover art on LCD
- AirPlay 1 (RAOP) fallback for older senders
- PTP-synchronised multi-room playback (AirPlay 2 groups)
- DLNA/UPnP media renderer
- Squeezelite / Lyrion Music Server client
- Snapcast client for whole-home sync
- MPD client mode for a home music server
- Spotify Connect (via `cspot`, Premium required)
- Internet radio (HTTP/ICY streams, station list on SD, favourites)
- ALAC and AAC live-stream decoding for network sources
- Optional 44.1 → 48 kHz sinc resampling on network paths; native-rate output when the source allows
- Xiaomi MiPlay receiver (as in the reference board; optional)

### Networking

- Wi-Fi multi-network list with auto-failover between saved networks
- Hotspot (AP mode) captive-portal setup on first boot or when no network is known
- mDNS name `walkman.local`
- NTP time sync
- ~~Wired Ethernet (W5500)~~ dropped: no spare pins/space on a portable board (see section 16)

### Web UI and remote

- On-device web UI (served from SPIFFS/LittleFS): Wi-Fi setup, device name, settings, EQ, library upload, firmware OTA
- SMB / WebDAV share for iPhone Files app and desktops
- Optional companion app (library sync, EQ editor, firmware update)

### Listening features

- Scrobbling to Last.fm / ListenBrainz when Wi-Fi is up (queued offline)
- Podcast and audiobook mode: remembered positions per item, playback speed, chapter marks
- Lyrics display (.lrc files) on the LCD
- Alarm clock and sleep timer with fade-out
- Headphone detect and impedance-based automatic gain selection
- Per-headphone EQ profiles (AutoEq-style presets)
- Line-out / USB DAC passthrough mode for a desktop

### Developer and project tooling

- PlatformIO or ESP-IDF build setup with pinned dependencies
- CI build, clang-format / clang-tidy, unit tests on host
- Browser-based first flash page
- Docs site generated from `docs/`
- Target ESP-IDF v6.1+ if AirPlay 2 component is reused
- GPL-3.0 compliance notes and THIRD-PARTY-NOTICES file for the firmware

## 16. Fit to ESP32-S3-WROOM-2 N32R16V (32 MB flash, 16 MB PSRAM, 512 KB SRAM)

All figures are planning estimates, not measurements. First firmware milestone: measure
free heap (internal and PSRAM), CPU load and flash size per mode on the real board, then adjust.

### Rules that make everything fit

- **Runtime modes, one heavy stack at a time.** Switching mode stops the old stack and frees its
  memory; the device does not run all features at once (see mode table).
- **Internal SRAM (512 KB) is the scarce resource.** Wi-Fi, LWIP, TLS, BLE and DMA buffers need it;
  keep audio ring buffers, library cache, cover-art decode and web UI buffers in PSRAM.
- **Libraries sit on the SD card, not in flash:** tag index database and cover-art thumbnails live on SD.
- **Features are build-time flags** so any release can drop optional stacks (Spotify, Snapcast, etc.).
- **Radios on demand:** BLE off unless pairing/remote/DFU is needed; Wi-Fi off in Local mode to save battery.
- **Octal PSRAM/flash pins:** GPIO35-37 are reserved by the N32R16V module and unusable; plan
  remaining pins for display, SD, I²S, I²C, USB and keys accordingly.

### Modes

| Mode | Active stack | Notes |
|---|---|---|
| Local | SD library, all file decoders, gapless, EQ, UI | Wi-Fi off; lowest power; default |
| AirPlay / network sink | AirPlay 2 + AirPlay 1 + DLNA + mDNS + multi-room PTP | AirPlay and DLNA are light enough to run together |
| Network client (pick one) | Spotify Connect, Squeezelite/Lyrion, Snapcast, MPD or Internet radio | Selected in settings; only one loaded at once |
| USB DAC | USB Audio Class 2 device to PC / iPhone 15+ | OTG is one role at a time |
| USB storage | Mass storage of the SD card | Same OTG port; mutually exclusive with USB DAC |
| Setup / update | AP-mode captive portal, web UI, OTA, SMB/WebDAV upload | Wi-Fi on, playback paused |

Always available in any mode: BLE remote (AMS/ANCS, DFU) if enabled, UI, power, battery.
BLE and Wi-Fi coexist but share the 2.4 GHz radio; avoid heavy BLE traffic during AirPlay.

### Flash layout (32 MB)

| Region | Size | Contents |
|---|---|---|
| Bootloader, partition table, NVS, otadata, phy | ~0.2 MB | Settings, pairings, resume position |
| Recovery app | 1 MB | Small updater: flash from SD, BLE or USB if main app is bad |
| OTA slot 0 | 6 MB | Main firmware |
| OTA slot 1 | 6 MB | Main firmware (rollback / OTA target) |
| Assets filesystem (LittleFS) | 4 MB | Web UI, fonts, icons, EQ presets, splash |
| Core dump / logs | 0.5 MB | Crash info |
| Reserve | ~14 MB | Growth: second filesystem, larger app slots, cached station lists |

A full build with every optional stack is estimated at 3-4 MB, so 6 MB slots leave headroom.

### PSRAM budget (16 MB) per mode, estimated

| Use | Local | AirPlay / network | Notes |
|---|---|---|---|
| Audio decode + ring buffers | 1-2 MB | 3-4 MB | AirPlay needs a jitter buffer of a few seconds |
| Library index cache | 2-4 MB | 0 | Evicted when leaving Local |
| Cover art decode / scale | 1-2 MB | 1 MB | JPEG/PNG decode before 1-bit dither |
| Web UI / SMB / TLS buffers | 0 | 1-2 MB | Only in network and setup modes |
| App heap / misc | 1 MB | 1 MB | |
| **Estimated total** | **5-9 MB** | **6-8 MB** | Leaves several MB free |

### CPU (2 cores, 240 MHz) — pin tasks by core

- Core 0: Wi-Fi/BLE, networking, UI
- Core 1: decode and I²S feed
- FLAC, ALAC, AAC, MP3, Vorbis, Opus decode in real time up to 24-bit/192 kHz
- APE only at normal/high compression levels; "extra high/insane" may not decode in real time
- DSD played via DoP or native DSD through the CS43131; no DSD-to-PCM conversion on the S3
- MQA: no unfold; play the underlying lossless stream only
- Resampler (44.1 → 48 kHz) only on network paths; Local mode stays bit-perfect

### What was cut or limited to fit

- Wired Ethernet: dropped (pins, size, portable use)
- Classic Bluetooth A2DP: not in baseline; only via an optional external module
- Multiple network clients at the same time: replaced by "pick one"
- Spotify Connect: optional build flag (TLS plus Vorbis decode is heavy)
- USB DAC and mass storage: one at a time
- Companion app and web UI run on the phone/PC, not on the device
