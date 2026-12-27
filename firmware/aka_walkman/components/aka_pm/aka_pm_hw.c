// CPU frequency, the display's power-down and the PM locks.
#include <stdio.h>

#include "../aka_lcd/aka_lcd_port.h"
#include "aka_pm_board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define LCD_FUNCTION_SET 0x20
#define LCD_POWER_DOWN 0x04
#define DUMP_BYTES 2048

static const char *TAG = "pm";

static StaticSemaphore_t freq_storage;
static SemaphoreHandle_t freq_lock;
static int max_mhz; // behind freq_lock; 0 until first set

// Created before app_main: the audio engine may start before this module.
__attribute__((constructor)) static void create_lock(void)
{
    freq_lock = xSemaphoreCreateMutexStatic(&freq_storage);
}

void aka_pm_set_max_mhz(int mhz)
{
    xSemaphoreTake(freq_lock, portMAX_DELAY);
    if (mhz != max_mhz) {
        const esp_pm_config_t config = {.max_freq_mhz = mhz, .min_freq_mhz = AKA_PM_MHZ_IDLE};
        // esp_pm logs its whole table on every change, under the same tag as
        // this component.
        const esp_log_level_t level = esp_log_level_get(TAG);
        esp_log_level_set(TAG, ESP_LOG_WARN);
        const esp_err_t err = esp_pm_configure(&config);
        esp_log_level_set(TAG, level);
        if (err == ESP_OK) {
            max_mhz = mhz;
        } else {
            ESP_LOGE(TAG, "cpu_mhz=%d rc=%s", mhz, esp_err_to_name(err));
        }
    }
    xSemaphoreGive(freq_lock);
}

int aka_pm_max_now_mhz(void)
{
    xSemaphoreTake(freq_lock, portMAX_DELAY);
    const int mhz = max_mhz;
    xSemaphoreGive(freq_lock);
    return mhz;
}

void aka_pm_display(bool on)
{
    const uint8_t command = (uint8_t)(LCD_FUNCTION_SET | (on ? 0 : LCD_POWER_DOWN));
    aka_lcd_port_lock();
    const esp_err_t err = aka_lcd_port_send(false, &command, sizeof(command));
    aka_lcd_port_unlock();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "display %s rc=%s", on ? "on" : "off", esp_err_to_name(err));
    }
}

static void count_lock(aka_pm_locks_t *locks, const aka_pm_lock_line_t *lock)
{
    if (lock->type[0] == 'C') {
        locks->cpu += lock->held;
    } else if (lock->type[0] == 'A') {
        locks->apb += lock->held;
    } else {
        locks->no_sleep += lock->held;
    }
}

// Reads the table that esp_pm prints; there is no other way to ask. Without
// memory for it, one lock is reported, so that nothing sleeps.
aka_pm_locks_t aka_pm_locks(bool print)
{
    const aka_pm_locks_t unknown = {.no_sleep = 1};
    char *dump = heap_caps_calloc(1, DUMP_BYTES, MALLOC_CAP_SPIRAM);
    if (dump == NULL) {
        return unknown;
    }
    FILE *stream = fmemopen(dump, DUMP_BYTES - 1, "w");
    if (stream == NULL) {
        heap_caps_free(dump);
        return unknown;
    }
    const esp_err_t err = esp_pm_dump_locks(stream);
    fclose(stream);
    aka_pm_locks_t locks = err == ESP_OK ? (aka_pm_locks_t){0} : unknown;
    for (char *line = dump, *end = NULL; (end = strchr(line, '\n')) != NULL; line = end + 1) {
        *end = '\0';
        aka_pm_lock_line_t lock;
        if (aka_pm_lock_parse(line, &lock) && aka_pm_lock_blocks_sleep(&lock)) {
            count_lock(&locks, &lock);
            if (print) {
                printf("pm: lock %s %s held=%d\n", lock.name, lock.type, lock.held);
            }
        }
    }
    heap_caps_free(dump);
    return locks;
}
