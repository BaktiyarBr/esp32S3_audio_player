// The microSD card, mounted at /sdcard over SDMMC. FAT32 and exFAT with long
// UTF-8 names; read files with the usual fopen/open calls.
//
// Events (aka_events.h, payload aka_event_sd_t): AKA_EVENT_SD_MOUNTED,
// AKA_EVENT_SD_REMOVED and AKA_EVENT_SD_ERROR. The board has no card-detect
// pin, so removal is noticed by a failed access or a 2 s status poll. After a
// removal the card is mounted again when one is back.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define AKA_SD_MOUNT_POINT "/sdcard"
// Longest path aka_sd_join() returns, in bytes without the terminator.
#define AKA_SD_PATH_MAX 255

// Mounts the card; ESP_OK if it already is. ESP_ERR_NOT_FOUND: no card.
// ESP_ERR_NOT_SUPPORTED: the card holds neither FAT nor exFAT. Also makes the
// driver mount a card inserted later.
esp_err_t aka_sd_mount(void);

// Flushes open files, unmounts, and stays unmounted until aka_sd_mount().
// ESP_OK if nothing was mounted.
esp_err_t aka_sd_unmount(void);

bool aka_sd_is_mounted(void);

// Writes "/sdcard/<path>" to out. ESP_ERR_INVALID_ARG for an empty path or a
// ".." segment, ESP_ERR_INVALID_SIZE if the result is longer than
// AKA_SD_PATH_MAX or does not fit in out_size. On error out is left alone.
esp_err_t aka_sd_join(char *out, size_t out_size, const char *path);

// Reads 4 MB of the test WAV and logs "sd: read_kBps=<n>".
esp_err_t aka_sd_bench(void);
