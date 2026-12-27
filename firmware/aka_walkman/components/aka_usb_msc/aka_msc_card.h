// The SD card by sectors, for the computer. Only between aka_sd_unmount() and
// aka_sd_mount(): this and aka_sd use the same SDMMC controller. One task at a
// time.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// ESP_ERR_NOT_FOUND: no card answers.
esp_err_t aka_msc_card_open(uint32_t *sectors);
void aka_msc_card_close(void);
bool aka_msc_card_present(void);
// `data` must be DMA capable. A failed transfer is tried again twice, at a
// lower clock if the signal was bad.
bool aka_msc_card_read(uint8_t *data, uint32_t lba, uint32_t count);
bool aka_msc_card_write(const uint8_t *data, uint32_t lba, uint32_t count);
