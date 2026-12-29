# Third-party notices

The firmware in `firmware/aka_walkman/` (and the recovery app in
`firmware/recovery/`) is GPL-3.0 ([`LICENSE`](LICENSE)). This file lists what it
is built from. [`docs/licensing.md`](docs/licensing.md) says what that means when
you share it, and which questions are still open.

`firmware/aka_walkman/tools/check_licenses.py` reads the tables whose columns are
Name, Where, Version or commit, Licence and Link. A new component needs a row in
one of them; paths are relative to `firmware/aka_walkman/`.

## This repository's own components

Written for this firmware. Third-party code inside some of them has its own row
further down.

| Name | Where | Version or commit | Licence | Link |
|---|---|---|---|---|
| aka_walkman components | `components/aka_airplay`, `components/aka_ams_ancs`, `components/aka_audio`, `components/aka_ble`, `components/aka_clock`, `components/aka_codec`, `components/aka_codec_aac`, `components/aka_codec_ape`, `components/aka_codec_flac`, `components/aka_codec_mp3`, `components/aka_codec_vorbis`, `components/aka_codec_wavpack`, `components/aka_codec_wma`, `components/aka_console`, `components/aka_core`, `components/aka_cs43131`, `components/aka_diag`, `components/aka_dlna`, `components/aka_dsd`, `components/aka_dsp`, `components/aka_headphones`, `components/aka_input`, `components/aka_lcd`, `components/aka_library`, `components/aka_lyrics`, `components/aka_lyrion`, `components/aka_mode`, `components/aka_mpd`, `components/aka_ota`, `components/aka_player`, `components/aka_pm`, `components/aka_power`, `components/aka_scrobble`, `components/aka_sd`, `components/aka_settings`, `components/aka_snapcast`, `components/aka_spoken`, `components/aka_spotify`, `components/aka_stream`, `components/aka_tags`, `components/aka_ui`, `components/aka_usb_audio`, `components/aka_usb_msc`, `components/aka_web`, `components/aka_wifi` | this repository | GPL-3.0 | [LICENSE](LICENSE) |
| aka_walkman screens | `components/screens/aka_screen_alarm`, `components/screens/aka_screen_animation`, `components/screens/aka_screen_bluetooth`, `components/screens/aka_screen_extra`, `components/screens/aka_screen_library`, `components/screens/aka_screen_lyrics`, `components/screens/aka_screen_mpd`, `components/screens/aka_screen_now_playing`, `components/screens/aka_screen_settings`, `components/screens/aka_screen_spoken`, `components/screens/aka_screen_stations`, `components/screens/aka_screen_sysinfo` | this repository | GPL-3.0 | [LICENSE](LICENSE) |

## AirPlay

A git submodule. Its own `LICENSE`, `LICENSE-EXCEPTION` and
`THIRD-PARTY-NOTICES.md` come with it; see [`docs/airplay.md`](docs/airplay.md).
Only the parts named in `components/aka_airplay/CMakeLists.txt` are compiled.

| Name | Where | Version or commit | Licence | Link |
|---|---|---|---|---|
| airplay-esp32 (with a GPL section 7 permission for Espressif's binary libraries) | `third_party/airplay-esp32` | v0.3.0, `35be6fcb58f7224a50b9f8500482fa8a2a989307` | GPL-3.0-or-later | https://github.com/rbouteiller/airplay-esp32 |
| Resampler by David Bryant | in the airplay-esp32 submodule, components/audio-resampler | as in airplay-esp32 `35be6fc` | BSD-3-Clause | https://github.com/dbry/audio-resampler |

## Decoders

Copied into the component folders. Each folder or the component's `VENDORED.md`
or `README.md` says which files were taken and what was changed.

| Name | Where | Version or commit | Licence | Link |
|---|---|---|---|---|
| FAAD2 (AAC) | `components/aka_codec_aac/faad2` | 2.11.4 | GPL-2.0-or-later | https://github.com/knik0/faad2 |
| Apple Lossless (ALAC) | `components/aka_codec_aac/alac` | `c38887c` | Apache-2.0 | https://github.com/macosforge/alac |
| libdemac (Monkey's Audio), from Rockbox | `components/aka_codec_ape/demac` | `176f2d2` | GPL-2.0-or-later | https://github.com/Rockbox/rockbox |
| dr_flac (FLAC) | `components/aka_codec_flac/vendor` | 0.13.5, `09e1d68` | MIT-0 OR Unlicense | https://github.com/mackron/dr_libs |
| minimp3 (MP3) | `components/aka_codec_mp3/minimp3` | `43ca0d8b20ff6a03c69de11f355364fc290c0cb7` | CC0-1.0 | https://github.com/lieff/minimp3 |
| Tremor (Vorbis) | `components/aka_codec_vorbis/tremor` | `820fb32` | BSD-3-Clause | https://gitlab.xiph.org/xiph/tremor |
| libogg | `components/aka_codec_vorbis/libogg` | 1.3.6 | BSD-3-Clause | https://github.com/xiph/ogg |
| libopus (Opus) | `components/aka_codec_vorbis/opus` | 1.5.2 | BSD-3-Clause | https://github.com/xiph/opus |
| WavPack | `components/aka_codec_wavpack/libwavpack` | 5.8.1, `4827b98` | BSD-3-Clause | https://github.com/dbry/WavPack |
| WMA decoder from Rockbox (derived from FFmpeg, two headers from Tremor) | `components/aka_codec_wma/rockbox` | `176f2d2` | LGPL-2.1-or-later AND GPL-2.0-or-later AND BSD-3-Clause | https://github.com/Rockbox/rockbox |

Code from FAAD2 is copyright (c) Nero AG, www.nero.com

## File system and fonts

| Name | Where | Version or commit | Licence | Link |
|---|---|---|---|---|
| FatFs by ChaN, with ESP-IDF's layer around it; one line changed ([`docs/fatfs-patch.md`](docs/fatfs-patch.md)) | `components/fatfs` | FatFs R0.16, from ESP-IDF v6.1 | LicenseRef-FatFs AND Apache-2.0 | http://elm-chan.org/fsw/ff/ |
| X11 "misc-fixed" 5x8 and 4x6 fonts | glyph data in components/aka_lcd/aka_lcd_font_data.c | font-misc-misc, as in Arch Linux's xorg-fonts-misc 1.0.4-2 (the file is regenerated from it byte for byte) | LicenseRef-Public-Domain | https://gitlab.freedesktop.org/xorg/font/misc-misc |

## Managed components

Downloaded by the ESP-IDF component manager at the versions in
`dependencies.lock`; not stored in this repository.

| Name | Where | Version or commit | Licence | Link |
|---|---|---|---|---|
| mdns | `registry:espressif/mdns` | 1.16.1, `890f820c0d7768fe561adc9d3e39591a160d86b6` | Apache-2.0 | https://components.espressif.com/components/espressif/mdns |
| libsodium (Espressif's component of libsodium) | `registry:espressif/libsodium` | 1.0.22~1, `1e32ecf000d79db25389d44d29d04b61b72154d4` | ISC | https://components.espressif.com/components/espressif/libsodium |
| TinyUSB | `registry:espressif/tinyusb` | 0.21.0~6, `ab2826e0a23c14545e82aba1f3d4c68828937d91` | MIT | https://components.espressif.com/components/espressif/tinyusb |
| esp_littlefs | `registry:joltwallet/littlefs` | 1.23.4, `999328e76f1af43e8c12ba5e26dbce48a757eb9c` | MIT | https://components.espressif.com/components/joltwallet/littlefs |
| littlefs (inside esp_littlefs) | in joltwallet/littlefs, src/littlefs | as in esp_littlefs 1.23.4 | BSD-3-Clause | https://github.com/littlefs-project/littlefs |

## ESP-IDF and the libraries it brings

Not stored in this repository; linked into the image.

| Name | Where | Version or commit | Licence | Link |
|---|---|---|---|---|
| ESP-IDF | `registry:idf` | 6.1.0 (tag v6.1, `fff9895c82d744c7237be8847347bdd1b07c6643`) | Apache-2.0 | https://github.com/espressif/esp-idf |
| Wi-Fi libraries (binary only) | ESP-IDF, components/esp_wifi/lib | `7cd4d7b2b4acc38aead43b029ac9409c3eba9c54` | Apache-2.0 | https://github.com/espressif/esp32-wifi-lib |
| PHY libraries (binary only) | ESP-IDF, components/esp_phy/lib | `5695f4f38108658bc4a33e4712c1ebcb34911434` | Apache-2.0 | https://github.com/espressif/esp-phy-lib |
| Coexistence library (binary only) | ESP-IDF, components/esp_coex/lib | `ddc56fa524a38df3098d2f36475fbe3eefe9b4f4` | Apache-2.0 | https://github.com/espressif/esp-coex-lib |
| Bluetooth controller library (binary only) | ESP-IDF, components/bt/controller | `0a08c4b32f3666003080b662a1a61794da24ff0f` | Apache-2.0 | https://github.com/espressif/esp32c3-bt-lib |
| NimBLE (Bluetooth host) | ESP-IDF, components/bt/host/nimble | `139cada0ae932957fa06ba37d17e3c9c2c95c773` | Apache-2.0 | https://github.com/espressif/esp-nimble |
| FreeRTOS kernel | ESP-IDF, components/freertos | V10.5.1, as in ESP-IDF v6.1 | MIT | https://www.freertos.org |
| lwIP | ESP-IDF, components/lwip | 2.2.0, `c6f2f878e7b0f86033214b85547d579be43351e3` | BSD-3-Clause | https://github.com/espressif/esp-lwip |
| Mbed TLS and TF-PSA-Crypto | ESP-IDF, components/mbedtls | 4.1.0, `a2b32072ea898afc1ed5b6caf6931e36028c91d6` | Apache-2.0 OR GPL-2.0-or-later | https://github.com/espressif/mbedtls |
| wpa_supplicant | ESP-IDF, components/wpa_supplicant | as in ESP-IDF v6.1 | BSD-3-Clause | https://w1.fi/wpa_supplicant/ |
| http_parser | ESP-IDF, components/http_parser | 2.x, as in ESP-IDF v6.1 | MIT | https://github.com/nodejs/http-parser |
| TLSF heap allocator | ESP-IDF, components/heap/tlsf | as in ESP-IDF v6.1 | BSD-3-Clause | https://github.com/espressif/tlsf |
| Xtensa HAL | ESP-IDF, components/xtensa | as in ESP-IDF v6.1 | MIT | https://github.com/espressif/esp-idf/tree/v6.1/components/xtensa |
| picolibc (C library) | ESP-IDF toolchain | 1.8.10 (toolchain esp-15.2.0_20251204) | BSD-3-Clause | https://github.com/picolibc/picolibc |
| libgcc and libstdc++ | ESP-IDF toolchain | GCC 15.2.0 (toolchain esp-15.2.0_20251204) | GPL-3.0-or-later WITH GCC-exception-3.1 | https://gcc.gnu.org |

## Used to build, test or flash; not in the image

| Name | Where | Version or commit | Licence | Link |
|---|---|---|---|---|
| Unity (host tests) | ESP-IDF, components/unity | 2.6.0, `bf560290f6020737eafaa8b5cbd2177c3956c03f` | MIT | https://github.com/ThrowTheSwitch/Unity |
| OpenSSL (host tests) | installed on the computer | the computer's version | Apache-2.0 | https://www.openssl.org |
| zlib (host tests) | installed on the computer | the computer's version | Zlib | https://zlib.net |
| esp-web-tools (browser flashing page) | loaded by web-flash/index.html from unpkg.com | 10.5.2 | Apache-2.0 | https://github.com/esphome/esp-web-tools |

## Used as a reference only; no file of theirs is here

| Name | Where | Version or commit | Licence | Link |
|---|---|---|---|---|
| squeezelite: `components/aka_lyrion` follows the SlimProto message layout of `slimproto.h` and `slimproto.c` and takes the remote key codes of `ir.c`. Copyright (c) Adrian Smith 2012-2015, Ralph Irving 2015-2026 | reference | `b02a9ac77794c9914fa2b70caa98010e9f23cc2d` | GPL-3.0-or-later | https://github.com/ralph-irving/squeezelite |
| Snapcast: `components/aka_snapcast` is written after its protocol (`doc/binary_protocol.md`, client, encoders, message types). Copyright Johannes Pohl and contributors | reference | v0.31.0, `cf2be07155b850fd3d660416164970688179ce5c` | GPL-3.0 | https://github.com/badaix/snapcast |
| cspot, as vendored in `p44-cspot`: `components/aka_spotify` follows its protocol, and `aka_sp_shannon.c` is written after its `Shannon.cpp` | reference | not recorded | GPL-3.0-or-later | https://github.com/feelfreelinux/cspot |
| librespot: how a Spotify Connect client behaves | reference | not recorded | MIT | https://github.com/librespot-org/librespot |

Snapcast and squeezelite add no library: the decoders are this project's own.
Nothing from Spotify's applications is used: no code, key, token or client id.

## Apple's constants in the AirPlay receiver: no licence

airplay-esp32's notices say that these are not its authors' work and that
**neither the GPL nor any other terms license them**. They are compiled into the
firmware when `CONFIG_AKA_AIRPLAY` is on. See
[`docs/licensing.md`](docs/licensing.md#open-questions).

| Part | File in the submodule |
|---|---|
| AirPlay RSA key | `main/rtsp/rtsp_rsa.c` |
| FairPlay handshake response tables | `main/rtsp/rtsp_fairplay.c` |

## Elsewhere in the repository; not part of the firmware

These are not GPL-3.0 by this repository's `LICENSE` and keep their own terms.

| What | Folder or file | Terms |
|---|---|---|
| Datasheets | `datasheets/` | copyright of their manufacturers; no licence to redistribute is recorded |
| Symbols, footprints and 3D models converted from EasyEDA / LCSC with easyeda2kicad | `libs/` | no licence is recorded |
| Interactive BOM page: the script of InteractiveHtmlBom and the libraries it bundles (PEP, Split.js, lz-string) | `bom/ibom.html` | MIT; version not recorded |
| Flash images of the old Arduino sketch | `firmware/backup/` | built with Arduino-ESP32 and the libraries the sketch includes, among them an MP3 decoder (`mp3dec.h`, Helix) whose licence is not GPL compatible; no sources of the images are kept here |
| Old Arduino sketch and power-off test | `firmware/player_250ohm/`, `firmware/kill_test/` | this repository's own; reference only |
