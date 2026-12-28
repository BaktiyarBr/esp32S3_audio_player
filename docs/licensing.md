# Licensing

This is a description for people who build and share the firmware, not legal
advice. The list of what it is built from is
[`THIRD-PARTY-NOTICES.md`](../THIRD-PARTY-NOTICES.md).

## The firmware is GPL-3.0

The AirPlay receiver reuses [airplay-esp32](https://github.com/rbouteiller/airplay-esp32),
which is GPL-3.0-or-later. A program that contains it can only be passed on under
the GPL, so the firmware as a whole is **GPL-3.0** ([`LICENSE`](../LICENSE)).

Building without AirPlay (`CONFIG_AKA_AIRPLAY=n`) does not change that: other
parts are GPL too (FAAD2, libdemac, parts of the Rockbox WMA decoder), and the
project's own code is published under GPL-3.0.

This covers the firmware. It does not cover the hardware design files, the
datasheets or the other material listed at the end of the notices.

## Sharing it

For yourself you can build and change what you like. The duties start when you
give it to someone else: the source, a built image, a flashed player, or a web
page that serves an image.

- **Give the source with it.** Whoever gets a binary must be able to get the
  *complete corresponding source*: this repository at the commit you built, the
  airplay-esp32 submodule at its commit, the managed components at the versions
  in `dependencies.lock`, your changes, and what is needed to build it
  ([`building.md`](building.md)). A link to the original project is not enough if
  you changed or added anything.
- **Keep it GPL-3.0.** You may not add terms that take away rights the GPL gives,
  such as "non-commercial only".
- **Keep the notices.** Pass on `LICENSE`, `THIRD-PARTY-NOTICES.md` and the
  licence files in the folders. The BSD, MIT, ISC and Apache parts require their
  copyright notices with binaries too. FAAD2 asks for this line: "Code from FAAD2
  is copyright (c) Nero AG, www.nero.com".
- **Say what you changed**, and when.
- **Let them install their own build.** For a player you hand over, tell them
  that the serial port (J5) takes any firmware
  ([`ota.md`](ota.md#serial-flashing)) and that updates from the SD card need a
  key: theirs, after they rebuild with it ([`ota.md`](ota.md#your-own-key)).
  Never give away your private key.

The GPL gives no warranty, and you give none unless you say so.

## Closed codecs: `esp_audio_codec`

Espressif's `esp_audio_codec` (ALAC, AAC and others) is **not used and must not
be added**. It comes only as compiled libraries, and its licence limits use to
Espressif's chips. The GPL does not allow such a limit on a combined program.

airplay-esp32 itself can use it under an extra permission
(`LICENSE-EXCEPTION`). That permission covers airplay-esp32's own code only, not
the other GPL code in this firmware. The player uses FAAD2 and Apple's ALAC
decoder instead. `tools/check_licenses.py` fails if `esp_audio_codec` appears in
a `dependencies.lock`.

## The reference board on oshwhub

The idea of an ESP32-S3 with a CS43131 as an AirPlay receiver was compared with
the board [bilezhou/project_ubvrsqyi on oshwhub](https://oshwhub.com/bilezhou/project_ubvrsqyi).
Its own board files are **CC BY-NC-SA 4.0**: no commercial use, and derived work
under the same terms. **Nothing from it is in this repository.** Do not copy its
files into the project: those terms cannot be combined with the GPL.

## Open questions

These are not settled. Settle them for yourself before you give the firmware to
others.

1. **Apple's constants have no licence.** airplay-esp32 contains an AirPlay RSA
   private key (`main/rtsp/rtsp_rsa.c`) and FairPlay handshake tables
   (`main/rtsp/rtsp_fairplay.c`) that come from Apple's implementation. Its
   authors say that neither the GPL nor any other terms license them. Every image
   with AirPlay contains them. `CONFIG_AKA_AIRPLAY=n` leaves them out of the
   image; the source in the submodule still holds them.
2. **Binary-only libraries next to GPL code.** ESP-IDF's Wi-Fi, radio,
   coexistence and Bluetooth libraries are Apache-2.0 but come without source.
   airplay-esp32's extra permission allows the link for its own code only. The
   authors of FAAD2, libdemac and the Rockbox decoder gave no such permission.
3. **The player shows no legal notices.** GPL-3.0 asks programs with an
   interactive interface to show a copyright and no-warranty notice (section 5d),
   and FAAD2 asks for its line above. Neither the screens nor the serial console
   do that yet.
4. **Versions not recorded.** Which versions of cspot and librespot the Spotify
   code was written after, and which release the fonts came from, was not noted.

## Checking

```sh
python3 firmware/aka_walkman/tools/check_licenses.py
```

It fails when a component has no entry in the notices or a licence is not on the
allow-list in the script, and it warns about the files of question 1. Run it
after adding or updating a component. It checks what the notices say; whether a
new component's licence is stated correctly is for you to read.
