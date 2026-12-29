// What aka_sd.c needs from the hardware: SDMMC and FatFs on the board
// (aka_sd_idf.c), a fake card in the host tests.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    bool exfat;
    uint32_t size_mb;
    int bus_width; // 1 or 4
    uint32_t khz;
} aka_sd_card_info_t;

// Held around every change of the mount state.
void aka_sd_port_lock(void);
void aka_sd_port_unlock(void);

// Powers up the card with this bus width and clock limit. ESP_ERR_TIMEOUT: no
// answer. On error nothing is left open.
esp_err_t aka_sd_port_card_open(int bus_width, uint32_t max_khz);

// Mounts the open card at /sdcard. ESP_ERR_NOT_SUPPORTED: no FAT or exFAT.
esp_err_t aka_sd_port_fs_mount(aka_sd_card_info_t *info);

bool aka_sd_port_card_present(void);

// While nothing is mounted: does a card in the socket answer? Cheap and silent,
// so that the poll can ask every 2 s.
bool aka_sd_port_card_answers(void);

// Writes out the files that are open for writing.
esp_err_t aka_sd_port_flush(void);

// Unmounts and releases the card. Safe while files are open: they return errors.
void aka_sd_port_close(void);

// Silences the SDMMC driver's own logs, for the probes that expect to fail.
void aka_sd_port_quiet(bool quiet);
