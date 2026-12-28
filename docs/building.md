# Building, flashing and testing

The firmware is in `firmware/aka_walkman/` and builds with plain ESP-IDF
**v6.1** (`idf.py`) for the ESP32-S3-WROOM-2 N32R16V. The commands start at the
repository root and are for Linux.

## Once

1. Install ESP-IDF v6.1 (the paths below assume `~/lib/esp-idf`):

   ```sh
   git clone -b v6.1 --recursive https://github.com/espressif/esp-idf.git ~/lib/esp-idf
   ~/lib/esp-idf/install.sh esp32s3
   ```

2. Fetch the AirPlay receiver, a git submodule:

   ```sh
   git submodule update --init
   ```

3. Decide about the update key. Without one, the first build makes a **test
   key** in `firmware/aka_walkman/keys/` and warns on every build. Before you
   rely on a player, [use your own](ota.md#your-own-key).

## Build

```sh
. ~/lib/esp-idf/export.sh
cd firmware/aka_walkman
idf.py set-target esp32s3     # once per checkout
idf.py build
```

`export.sh` is needed once in every new shell. The first build downloads the
managed components at the versions in `dependencies.lock` (network needed once).
`dependencies.lock` is committed; do not delete it, or newer versions may be
taken. After changing a version on purpose, commit the new lock file, update
[`THIRD-PARTY-NOTICES.md`](../THIRD-PARTY-NOTICES.md) and run the licence check.

The options are in `idf.py menuconfig`; the defaults come from
`sdkconfig.defaults` and the components' files of the same name. `sdkconfig` is
generated and not committed.

The recovery app is a second, small project:

```sh
cd firmware/recovery
idf.py set-target esp32s3     # once
idf.py build
```

**Known fault:** at present the recovery app does not compile. It stops at
`the console stack in PSRAM needs CONFIG_SPIRAM_XIP_FROM_PSRAM`, because its
`sdkconfig.defaults` lacks that option. The workflow therefore does not build it.

## Flash

Connect USB to port J5 (the CP2102N serial bridge).

```sh
cd firmware/aka_walkman
idf.py -p /dev/ttyUSB0 flash monitor     # Ctrl+] leaves the monitor
```

This keeps the player's settings. It writes the player into slot `ota_0` and
selects it, but **not** the recovery app, which has to be flashed once:

```sh
cd ../recovery
idf.py -p /dev/ttyUSB0 app-flash
```

On a blank board flash the player first. Updates from the SD card, rollback and
recovery are in [`ota.md`](ota.md). A browser can flash a whole image instead,
which **erases the settings**; see [`web-flash/`](../web-flash/index.html) and
below.

## Host tests

They run on the computer, without a board. They need CMake, a C compiler, the
OpenSSL and zlib headers (`libssl-dev` and `zlib1g-dev` on Debian and Ubuntu)
and the Unity copy inside ESP-IDF, so load ESP-IDF first. With `ffmpeg`, `ffprobe`, `flac` and `lame`
installed the test-file tools are tested too; without them those tests are
skipped.

```sh
. ~/lib/esp-idf/export.sh
cmake -S firmware/aka_walkman/tests/host -B /tmp/host-build
cmake --build /tmp/host-build -j 4
ctest --test-dir /tmp/host-build -j 4 --output-on-failure
```

Every `components/<name>/host_tests/test_*.c` is picked up by itself.

The workflow [`.github/workflows/firmware.yml`](../.github/workflows/firmware.yml)
runs these builds and tests in the `espressif/idf:v6.1` container.

## Format

`firmware/aka_walkman/.clang-format` is the style. The tree is formatted with
**clang-format 23.1.5**; other versions may disagree in places. To get that one
without installing anything system-wide:

```sh
python3 -m venv ~/.venvs/clang-format
~/.venvs/clang-format/bin/pip install clang-format==23.1.5
export CLANG_FORMAT=~/.venvs/clang-format/bin/clang-format
```

```sh
bash firmware/aka_walkman/tools/format_check.sh          # exit 1 and names the files
bash firmware/aka_walkman/tools/format_check.sh --fix    # formats them
```

It covers `main/` and `components/aka_*`, screens included. Vendored code and
the generated test vectors are left alone (`.clang-format-ignore`).

## Static analysis

`firmware/aka_walkman/.clang-tidy` turns on the `bugprone` and `performance`
checks. It runs over the host build, so it sees the portable code, not the files
that only the chip can compile:

```sh
. ~/lib/esp-idf/export.sh
cmake -S firmware/aka_walkman/tests/host -B /tmp/host-build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
run-clang-tidy -p /tmp/host-build -j 4 -quiet "$PWD/firmware/aka_walkman/components/(screens/)?aka_[a-z0-9_]+/[^/]+\.c$"
```

It reports findings; they are advice and fail nothing.

## Licences

```sh
python3 firmware/aka_walkman/tools/check_licenses.py
```

It fails when a component has no entry in the notices, when a licence cannot be
combined with GPL-3.0, or when the closed `esp_audio_codec` shows up. The host
tests run it too. See [`licensing.md`](licensing.md).

## A single image for the browser

After building both projects (without the recovery app, add `--no-recovery`;
flashing such an image erases the one on the player):

```sh
. ~/lib/esp-idf/export.sh
bash web-flash/make_image.sh                       # writes web-flash/aka_walkman_merged.bin
python3 -m http.server --bind 127.0.0.1 -d web-flash 8000
```

Open `http://localhost:8000` in Chrome or Edge on a computer and read the
warning on the page first. The image is not committed and nothing is published.
Read [`licensing.md`](licensing.md) before you give an image to anyone.
