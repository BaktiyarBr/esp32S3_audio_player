# Firmware update, rollback and recovery

The player updates itself from the SD card. A bad update goes back to the
previous firmware by itself, and a small recovery app can install an image when
the player cannot.

> **Replace the test key.** Without a key of your own, the build makes a
> **test key pair** in `firmware/aka_walkman/keys/` and prints a warning on every
> build. That key is not secret and exists only in that checkout. Before you rely
> on the player, [use your own key](#your-own-key).

## Where things live

| Partition | Offset | Size | What |
|---|---|---|---|
| `otadata` | 0xf000 | 8 KB | which slot boots |
| `recovery` (factory) | 0x20000 | 1 MB | the recovery app (`firmware/recovery/`) |
| `ota_0` | 0x120000 | 6 MB | firmware slot |
| `ota_1` | 0x720000 | 6 MB | firmware slot |

A serial flash (`idf.py flash` in `firmware/aka_walkman`) writes `ota_0` and
selects it. An update writes the slot that is not running.

## First setup

```sh
. ~/lib/esp-idf/export.sh
cd firmware/aka_walkman
AKA_VERSION=1.0.0 idf.py reconfigure build
idf.py -p /dev/ttyUSB0 flash          # the player, into ota_0

cd ../recovery
idf.py set-target esp32s3             # once
idf.py build
idf.py -p /dev/ttyUSB0 app-flash      # the recovery app, into the factory partition
```

The recovery app has to be flashed once. `idf.py flash` for the player does not
write it. In `firmware/recovery`, `flash` and `app-flash` both write the factory
partition and nothing else, so flash the player first on a blank board.

## Your own key

Updates are signed with ECDSA P-256. The public half,
`firmware/aka_walkman/keys/update_pub.pem`, is compiled into the player and the
recovery app; only images signed with the private half are installed.

```sh
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out ~/aka_update_key.pem
openssl pkey -in ~/aka_update_key.pem -pubout -out firmware/aka_walkman/keys/update_pub.pem
```

- Keep the private key outside the repository and back it up. Without it you can
  only get new firmware onto the player over serial.
- `keys/` is ignored by git, so that no key is committed by accident. To keep
  your public key in the repository: `git add -f firmware/aka_walkman/keys/update_pub.pem`.
- Build and flash **both** the player and the recovery app again. A player checks
  updates with the key it was built with.

`tools/make_test_key.sh` makes the test pair (`-f` replaces an earlier test
pair). It never overwrites a key that is not a test key.

## Making an update

```sh
cd firmware/aka_walkman
AKA_VERSION=1.1.0 idf.py reconfigure build
python3 tools/sign_image.py build/aka_walkman.bin ~/aka_update_key.pem -o out/aka_walkman.bin
```

This writes `out/aka_walkman.bin` and `out/aka_walkman.sig`. Run it with the
Python of ESP-IDF (after `export.sh`), which has the `cryptography` package.

- The version must be `x.y` or `x.y.z`. Set it with `AKA_VERSION`, as an
  environment variable (then `reconfigure`) or as `idf.py -DAKA_VERSION=x.y.z build`
  (which stays set in that build folder). Without it the version comes from git
  and `sign_image.py` refuses the image.
- The recovery app builds only its own image; you never sign it.

## Installing

Copy both files to the folder `update` on the card:

```
/update/aka_walkman.bin
/update/aka_walkman.sig
```

Then do one of these:

- switch the player on (it looks at every start; see below for development
  builds),
- choose `Update` in the main menu and push the knob,
- type `ota sd` on the serial console.

Playback stops, the progress screen appears, the player restarts, and the two
files are renamed to `*.done`. Keep the battery charged and do not take the card
out. A power cut does no harm: the running firmware is not touched and boots as
before.

The image is checked **before** anything is erased, and what was written is read
back and checked again before the player switches to it.

| Message | Meaning |
|---|---|
| `ota: update ok version=<v> slot=<name>` | installed, the player restarts |
| `ota: signature missing` | no `.sig`, or it has the wrong length |
| `ota: signature invalid` | wrong key, or a file is damaged |
| `ota: board mismatch` | signed for another board |
| `ota: version not newer` | the version is not above the running one |
| `ota: size mismatch` | the `.bin` is not the file that was signed |
| `ota: read error` | the card failed or was removed |
| `ota: flash error` | writing or reading back the slot failed |
| `ota: running image not confirmed yet` | wait 30 s after an update |

The menu and the console show the same errors; the screen shows `E03 UPDATE
FAILED`. At start-up an old file that is still on the card (`version not newer`)
is only logged.

A **development build** (one whose version is not a plain `x.y` or `x.y.z`, as
when it comes from git) installs nothing at start by itself: a file left on the
card would replace what you just flashed. `Update` and `ota sd` still work. A
version that is only a git hash counts as older than any release; one made from
a tag, such as `v1.0-3-gabc1234`, is compared as 1.0. A build made exactly on a
tag `x.y.z` counts as a release.

To install the same or an older version over a release, type `ota sd force` on
the serial console (the signature and board are still checked), use the recovery
app, which accepts any version, or flash over serial.

## Rollback

A freshly installed image is **on trial**. It is confirmed (`ota: image
confirmed`) when it has started and stayed up for 30 s. If it crashes, hangs and
is switched off, or is switched off for any other reason before that, the next
start goes back to the previous firmware and logs `ota: rollback`.

An image flashed over serial is never on trial.

After a rollback the player does not look at the card by itself for that one
start, so an image whose files could not be renamed is not installed again at
once.

### What rollback does not cover

The board keeps ESP-IDF's stock bootloader, which knows nothing about trials. The
new image keeps the trial itself: as one of its first steps it marks its own
`otadata` entry so that the bootloader skips it (see
`components/aka_ota/include/aka_ota_slots.h`). Two limits follow:

- **An image that dies before that step is not rolled back.** The step runs early
  in ESP-IDF's start-up, as soon as the flash driver is ready. A fault before it
  (in the C runtime, memory or flash setup) makes the player restart over and
  over. Holding MX1 does not help, because that check comes later still. The way
  back is a serial flash.
- An image built without the `aka_ota` component is not on trial at all.

Closing the first limit takes the bootloader's own rollback: set
`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` in `sdkconfig.defaults` and flash the
player over serial once, which writes a new bootloader. The code here is meant to
work with it, but that has not been built or tried on the board. It has not been
done because it changes the bootloader.

## Recovery app

It shows `RECOVERY`, looks for the same two files and installs them with the
same signature check, whatever their version. It never writes the slot that
would boot otherwise.

It starts:

- when **MX1 is held while the player is switched on**. MX1 has to read clearly;
  if in doubt the player starts normally,
- with the console command `ota recovery`,
- by itself when neither slot holds a bootable image.

The first two are for one time only: switch the player off and on (hold the knob
for about 7 s, the power controller then cuts the power) and it starts the
previous firmware again. `reboot` on the serial console does the same. While a
new image is still on trial, `ota recovery` is refused.

Switching to recovery and back rewrites `otadata`. The entry of the running
firmware is kept in both of its sectors meanwhile, so a power cut during those
writes does not lose it (one more restart may be needed).

The recovery app never prints `aka_walkman: boot ok`; it says `recovery: this is
the recovery app, not the player`.

## Serial flashing

Flashing over serial (port J5) always works, whatever is in flash, because the
ESP32-S3 ROM does it. `idf.py flash` in `firmware/aka_walkman` returns the board
to a fresh `ota_0`.

`idf.py app-flash` writes `ota_0` without selecting it. After an update the board
may be running `ota_1`, so use `flash`.

## Test option: update files over serial

For a board whose card cannot be taken to a computer. It is **off by default**;
leave it off in firmware you use.

```sh
cd firmware/aka_walkman
idf.py menuconfig                      # enable AKA_OTA_SERIAL_PUT
idf.py build flash
python3 tools/put_update.py put out/aka_walkman.bin    # sends the .sig too
python3 tools/put_update.py stat                       # what is in /update
python3 tools/put_update.py rm                         # removes what it put there
```

The player then has the console command `ota put`, which writes only
`/update/aka_walkman.bin` and `.sig` and checks a CRC-32 of the whole file. The
script remembers what it sent (`--state`, by default under `.job/`) and refuses
to touch any other file of those names or their `.done` names. A 1.3 MB image
takes about two minutes.

Such a test build also logs an `ota: diag` line when it refuses a signature. It
helps to tell a bad file from a fault on the board
(`components/aka_ota/aka_ota_diag.c`) and changes nothing about what is refused.

## Secure boot and flash encryption

**Secure boot and flash encryption are not enabled.** The signature check above
is done by the firmware: it protects the update path (the card), not the chip.
Anyone with the serial port can flash anything and read the flash.

Both can be added later. They burn eFuses, which cannot be undone, and a mistake
can leave a board that accepts no new firmware. Read ESP-IDF's *Secure Boot V2*
and *Flash Encryption* guides first, and plan how recovery and development will
work before enabling either.
