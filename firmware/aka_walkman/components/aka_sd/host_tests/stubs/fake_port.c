#include <stdio.h>
#include <string.h>

#include "aka_sd_port.h"
#include "fake_port.h"

#define FAKE_SIZE_MB 30436

fake_card_t fake_card;
fake_calls_t fake_calls;
static int open_width;
static uint32_t open_khz;

void fake_port_reset(void)
{
    fake_card = (fake_card_t){.inserted = true, .fs_result = ESP_OK};
    fake_calls = (fake_calls_t){0};
}

void aka_sd_port_lock(void)
{
    fake_calls.locked++;
}

void aka_sd_port_unlock(void)
{
    fake_calls.locked--;
}

esp_err_t aka_sd_port_card_open(int bus_width, uint32_t max_khz)
{
    const size_t used = strlen(fake_calls.opens);
    snprintf(fake_calls.opens + used, sizeof(fake_calls.opens) - used, "%d@%u ", bus_width,
             (unsigned)max_khz);
    if (!fake_card.inserted || fake_card.init_times_out
        || (bus_width == 4 && fake_card.four_bit_broken)) {
        return ESP_ERR_TIMEOUT;
    }
    if (fake_card.max_clean_khz != 0 && max_khz > fake_card.max_clean_khz) {
        return ESP_ERR_INVALID_CRC;
    }
    open_width = bus_width;
    open_khz = max_khz;
    return ESP_OK;
}

esp_err_t aka_sd_port_fs_mount(aka_sd_card_info_t *info)
{
    if (fake_card.fs_result == ESP_OK) {
        *info = (aka_sd_card_info_t){
            .exfat = fake_card.exfat,
            .size_mb = FAKE_SIZE_MB,
            .bus_width = open_width,
            .khz = open_khz,
        };
    }
    return fake_card.fs_result;
}

bool aka_sd_port_card_present(void)
{
    return fake_card.inserted;
}

bool aka_sd_port_card_answers(void)
{
    return fake_card.inserted;
}

esp_err_t aka_sd_port_flush(void)
{
    fake_calls.flushes++;
    return ESP_OK;
}

void aka_sd_port_close(void)
{
    fake_calls.closes++;
}

void aka_sd_port_quiet(bool quiet)
{
    fake_calls.quiet += quiet ? 1 : -1;
}
