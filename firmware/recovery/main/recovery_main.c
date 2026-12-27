// The recovery app: shows RECOVERY and installs /sdcard/update/aka_walkman.bin,
// with the same signature check as the player but any version, since it is here
// to repair. It never prints "boot ok": it is not the player.
//
// otadata was already given back by aka_ota at the start (see aka_ota_slots.h),
// so switching the player off and on returns to the firmware that ran before.
#include <stdio.h>

#include "aka_lcd.h"
#include "aka_module.h"
#include "aka_ota.h"
#include "aka_ota_files.h"
#include "aka_sd.h"
#include "aka_shutdown.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define POLL_MS 500
#define DONE_DELAY_MS 1500
#define SHUTDOWN_MS 3000
#define ROW(n) (8 * (n))
#define BAR_X 2
#define BAR_WIDTH 80
#define BAR_HEIGHT 7
#define BAR_INSIDE (BAR_WIDTH - 4)

static const char *TAG = "recovery";

typedef enum {
    WAITING_FOR_CARD,
    WAITING_FOR_FILE,
    FAILED, // until the card is taken out
} state_t;

static void show(const char *first, const char *second, int percent)
{
    aka_lcd_clear();
    aka_lcd_text(18, ROW(0), AKA_LCD_FONT_6X8, "RECOVERY");
    aka_lcd_invert_rect(0, 0, AKA_LCD_WIDTH, 8);
    aka_lcd_text(0, ROW(2), AKA_LCD_FONT_4X6, first);
    aka_lcd_text(0, ROW(3), AKA_LCD_FONT_4X6, second);
    if (percent >= 0) {
        aka_lcd_rect(BAR_X, ROW(4) + 2, BAR_WIDTH, BAR_HEIGHT, AKA_LCD_OUTLINE, true);
        const int filled = percent * BAR_INSIDE / 100;
        if (filled > 0) {
            aka_lcd_rect(BAR_X + 2, ROW(4) + 4, filled, BAR_HEIGHT - 4, AKA_LCD_FILLED, true);
        }
    }
    (void)aka_lcd_flush(); // a failure is logged by the driver
}

static void progress(void *ctx, int percent)
{
    int *shown = ctx;
    if (percent != *shown) {
        *shown = percent;
        show("Installing", "Keep it on", percent);
    }
}

static void restart(void)
{
    vTaskDelay(pdMS_TO_TICKS(DONE_DELAY_MS));
    aka_shutdown_run(SHUTDOWN_MS);
    esp_restart();
}

static state_t install(void)
{
    int shown = -1;
    const aka_ota_result_t result = aka_ota_run(false, progress, &shown);
    if (result == AKA_OTA_OK) {
        show("Update ok", "Restarting", 100);
        restart();
    }
    show("Update failed:", aka_ota_result_text(result), -1);
    return FAILED;
}

static state_t step(state_t state)
{
    if (!aka_sd_is_mounted()) {
        if (state != WAITING_FOR_CARD) {
            show("No SD card", "", -1);
        }
        return WAITING_FOR_CARD;
    }
    if (state == FAILED) {
        return state;
    }
    if (aka_ota_files_present(AKA_OTA_UPDATE_DIR)) {
        return install();
    }
    if (state != WAITING_FOR_FILE) {
        show("No update file", "in /update", -1);
    }
    return WAITING_FOR_FILE;
}

void app_main(void)
{
    const int failed_modules = aka_modules_run();
    ESP_LOGW(TAG, "this is the recovery app, not the player: fw=%s failed modules=%d",
             esp_app_get_description()->version, failed_modules);
    (void)aka_ota_report_rollback();
    show("Looking for", "an update", -1);
    state_t state = WAITING_FOR_FILE;
    // The first look must say what it found, even when nothing is new.
    if (aka_sd_is_mounted() && !aka_ota_files_present(AKA_OTA_UPDATE_DIR)) {
        state = WAITING_FOR_CARD;
    }
    for (;;) {
        state = step(state);
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}
