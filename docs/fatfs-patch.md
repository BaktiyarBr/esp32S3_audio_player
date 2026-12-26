# Local FatFs copy with exFAT

ESP-IDF hard-codes `FF_FS_EXFAT 0` in `ffconf.h`, with no Kconfig option. SD
cards of 64 GB and more come formatted as exFAT, so the firmware carries its own
copy of the component at `firmware/aka_walkman/components/fatfs/`. A project
component with the same name replaces the IDF one.

- **Copied from:** ESP-IDF v6.1, `components/fatfs/`
- **The only change**, in `src/ffconf.h`:

```diff
-#define FF_FS_EXFAT		0
+#define FF_FS_EXFAT		1
```

- **Left out:** `host_test/`, `test_apps/` and `test_fatfsgen/`, IDF's own tests.
  Their `sdkconfig.defaults` files would otherwise be read as ours, because the
  project collects every file of that name under `components/`.

`components/aka_sd/sdkconfig.defaults` sets `CONFIG_FATFS_USE_LABEL=y`: with
exFAT on, `ff.c` refers to that option in C code and does not compile while it
is off.

## Checking it

```sh
diff -r ~/lib/esp-idf/components/fatfs firmware/aka_walkman/components/fatfs
```

shows the one changed line and three "Only in" lines for the test folders.

## Moving to another IDF version

Delete the folder, copy the new `components/fatfs/`, remove the three test
folders, make the same one-line change and update the version above. The host
test `aka_sd.test_exfat` checks that the copy formats and reads exFAT.

FatFs is under its own BSD-style licence (see `src/ff.c`); the ESP-IDF files are
Apache-2.0. Both can be combined with GPL-3.0.
