#include <inttypes.h>

#include "aka_msc_card.h"
#include "aka_msc_session.h"
#include "board_pins.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "sdmmc_cmd.h"

#define TAG AKA_MSC_TAG
#define SD_SLOT SDMMC_HOST_SLOT_1 // the one aka_sd uses
#define TRIES 3
#define SECTOR_BYTES 512
#define LOW_KHZ 10000 // last resort on a noisy bus, as in aka_sd

static sdmmc_card_t card;
static bool open_now;

// The errors a bad signal causes, which a slower clock may cure (as in aka_sd).
static void slow_down_after(esp_err_t err)
{
    if (err != ESP_ERR_INVALID_CRC && err != ESP_ERR_INVALID_RESPONSE) {
        return;
    }
    const uint32_t khz = card.real_freq_khz > SDMMC_FREQ_DEFAULT ? SDMMC_FREQ_DEFAULT : LOW_KHZ;
    if ((int)khz >= card.real_freq_khz) {
        return;
    }
    esp_err_t rc = card.host.set_card_clk(card.host.slot, khz);
    if (rc == ESP_OK) {
        rc = card.host.get_real_freq(card.host.slot, &card.real_freq_khz);
    }
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "clock change rc=%s", esp_err_to_name(rc));
        return;
    }
    card.max_freq_khz = (int)khz;
    ESP_LOGW(TAG, "clock lowered khz=%d", card.real_freq_khz);
}

static esp_err_t open_at(int width, int khz)
{
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk = PIN_SD_CLK;
    slot.cmd = PIN_SD_CMD;
    slot.d0 = PIN_SD_D0;
    slot.d1 = PIN_SD_D1;
    slot.d2 = PIN_SD_D2;
    slot.d3 = PIN_SD_D3;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SD_SLOT;
    host.max_freq_khz = khz;
    host.flags = SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_DEINIT_ARG;
    if (width == 4) {
        host.flags |= SDMMC_HOST_FLAG_4BIT;
    }

    esp_err_t err = sdmmc_host_init();
    if (err == ESP_OK) {
        err = sdmmc_host_init_slot(SD_SLOT, &slot);
        if (err == ESP_OK) {
            err = sdmmc_card_init(&host, &card);
        }
        if (err != ESP_OK) {
            (void)sdmmc_host_deinit();
        }
    }
    return err;
}

esp_err_t aka_msc_card_open(uint32_t *sectors)
{
    static const int widths[] = {4, 1};
    static const int clocks[] = {SDMMC_FREQ_HIGHSPEED, SDMMC_FREQ_DEFAULT, LOW_KHZ};
    esp_err_t err = ESP_FAIL;
    for (size_t w = 0; w < sizeof(widths) / sizeof(widths[0]) && err != ESP_OK; w++) {
        for (size_t c = 0; c < sizeof(clocks) / sizeof(clocks[0]) && err != ESP_OK; c++) {
            err = open_at(widths[w], clocks[c]);
        }
    }
    if (err != ESP_OK) {
        return err == ESP_ERR_TIMEOUT ? ESP_ERR_NOT_FOUND : err;
    }
    if (card.csd.sector_size != SECTOR_BYTES) {
        (void)sdmmc_host_deinit();
        return ESP_ERR_NOT_SUPPORTED;
    }
    open_now = true;
    *sectors = (uint32_t)card.csd.capacity;
    return ESP_OK;
}

void aka_msc_card_close(void)
{
    if (!open_now) {
        return;
    }
    open_now = false;
    const esp_err_t err = sdmmc_host_deinit();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sd deinit rc=%s", esp_err_to_name(err));
    }
}

bool aka_msc_card_present(void)
{
    return open_now && sdmmc_get_status(&card) == ESP_OK;
}

bool aka_msc_card_read(uint8_t *data, uint32_t lba, uint32_t count)
{
    esp_err_t err = ESP_ERR_INVALID_STATE;
    for (int i = 0; open_now && i < TRIES; i++) {
        err = sdmmc_read_sectors(&card, data, lba, count);
        if (err == ESP_OK) {
            return true;
        }
        slow_down_after(err);
    }
    ESP_LOGE(TAG, "read lba=%" PRIu32 " rc=%s", lba, esp_err_to_name(err));
    return false;
}

// Writing the same sectors again does no harm.
bool aka_msc_card_write(const uint8_t *data, uint32_t lba, uint32_t count)
{
    esp_err_t err = ESP_ERR_INVALID_STATE;
    for (int i = 0; open_now && i < TRIES; i++) {
        err = sdmmc_write_sectors(&card, data, lba, count);
        if (err == ESP_OK) {
            return true;
        }
        slow_down_after(err);
    }
    ESP_LOGE(TAG, "write lba=%" PRIu32 " rc=%s", lba, esp_err_to_name(err));
    return false;
}
