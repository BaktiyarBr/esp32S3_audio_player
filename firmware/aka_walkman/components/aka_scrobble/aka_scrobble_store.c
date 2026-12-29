// The queue on the board, the settings and the clock. The settings' values are
// cached by aka_settings; the secret ones are read only here and go into the
// requests, never into the log.
#include <time.h>

#include "aka_scrobble_board.h"
#include "aka_scrobble_port.h"
#include "aka_settings.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define US_PER_MS 1000
#define MS_PER_S 1000
#define CLOCK_SET_AFTER 1700000000 // 2023: before it the clock was never set
#define TEXT_MAX 127

AKA_SETTING(lb_token, STRING, "", 0, TEXT_MAX, AKA_SETTING_SECRET);
AKA_SETTING(lastfm_session, STRING, "", 0, TEXT_MAX, AKA_SETTING_SECRET);
AKA_SETTING(lastfm_key, STRING, "", 0, TEXT_MAX, AKA_SETTING_SECRET);
AKA_SETTING(lastfm_secret, STRING, "", 0, TEXT_MAX, AKA_SETTING_SECRET);
// Tests only: a server that stands in for both services, and 5 s thresholds.
AKA_SETTING(scrobble_url, STRING, "", 0, TEXT_MAX, 0);
AKA_SETTING(scrobble_fast, BOOL, 0, 0, 1, 0);

static StaticSemaphore_t lock_memory;
static SemaphoreHandle_t lock;
static aka_scrobble_queue_t queue;
static uint32_t boot_id;

void aka_scrobble_port_lock(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

void aka_scrobble_port_unlock(void)
{
    xSemaphoreGive(lock);
}

void *aka_scrobble_port_alloc(size_t bytes)
{
    return heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_scrobble_port_free(void *memory)
{
    heap_caps_free(memory);
}

esp_err_t aka_scrobble_store_init(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_memory);
    char *work = aka_scrobble_port_alloc(AKA_SCROBBLE_WORK_BYTES);
    if (work == NULL) {
        return ESP_ERR_NO_MEM;
    }
    aka_scrobble_queue_init(&queue, AKA_SCROBBLE_FILE, work);
    // Tells this start's entries from older ones. Nothing is written to flash.
    boot_id = esp_random();
    return ESP_OK;
}

aka_scrobble_queue_t *aka_scrobble_store_queue(void)
{
    return &queue;
}

uint32_t aka_scrobble_store_count(void)
{
    aka_scrobble_port_lock();
    const uint32_t count = aka_scrobble_queue_load(&queue) == ESP_OK ? queue.count : 0;
    aka_scrobble_port_unlock();
    return count;
}

static void read_text(const char *key, char *out, size_t size)
{
    if (aka_settings_get_str(key, out, size) != ESP_OK) {
        out[0] = '\0';
    }
}

void aka_scrobble_store_config(aka_scrobble_config_t *config)
{
    read_text("lb_token", config->lb_token, sizeof(config->lb_token));
    read_text("lastfm_session", config->lastfm_session, sizeof(config->lastfm_session));
    read_text("lastfm_key", config->lastfm_key, sizeof(config->lastfm_key));
    read_text("lastfm_secret", config->lastfm_secret, sizeof(config->lastfm_secret));
    read_text("scrobble_url", config->url, sizeof(config->url));
}

bool aka_scrobble_store_fast(void)
{
    int32_t on = 0;
    return aka_settings_get_int("scrobble_fast", &on) == ESP_OK && on != 0;
}

int64_t aka_scrobble_store_unix_now(void)
{
    const time_t now = time(NULL);
    return now > CLOCK_SET_AFTER ? (int64_t)now : 0;
}

aka_scrobble_clock_t aka_scrobble_store_clock(void)
{
    const int64_t now_ms = esp_timer_get_time() / US_PER_MS;
    return (aka_scrobble_clock_t){
        .now_ms = now_ms,
        .unix_now = aka_scrobble_store_unix_now(),
        .up_s = (uint32_t)(now_ms / MS_PER_S),
        .boot = boot_id,
    };
}
