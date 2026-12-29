// The device half: holds the loaded index, runs loads and scans in a task of
// their own and follows the card.
#include <errno.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>

#include "aka_events.h"
#include "aka_lib_priv.h"
#include "aka_module.h"
#include "aka_sd.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define MODULE_PRIORITY 200
// Below the console and the card poll, on the core without the audio tasks.
#define TASK_PRIORITY 1
#define TASK_CORE 0
// Tag reading opens a decoder for the duration: a scan used 8.7 KB with the
// FLAC and AAC decoders built in.
#define TASK_STACK_BYTES 16384

#define JOB_LOAD 1u
#define JOB_SCAN 2u

// Longer than the card poll, which notices a removed card.
#define CARD_SETTLE_MS 2500
#define BUSY_POLL_MS 100
// The scan lets idle tasks run this often.
#define PAUSE_EVERY_US 200000
#define PAUSE_TICKS 2
#define US_PER_MS 1000

#define INDEX_PATH AKA_SD_MOUNT_POINT "/" AKA_LIB_INDEX_NAME
#define TEMP_PATH AKA_SD_MOUNT_POINT "/" AKA_LIB_TEMP_NAME

static StaticSemaphore_t lock_storage;
static SemaphoreHandle_t lock;

// Guarded by the lock.
static aka_lib_index_t *current;
static uint32_t pending; // jobs not yet started
static bool worker_running;
static bool scanning;
static esp_err_t last_scan = ESP_OK;

static atomic_bool abort_scan;

__attribute__((constructor)) static void create_lock(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_storage);
}

static void take(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

static void give(void)
{
    xSemaphoreGive(lock);
}

// ---- the loaded index ----

// The index in use, kept alive until release(); NULL if there is none.
static aka_lib_index_t *acquire(void)
{
    take();
    aka_lib_index_t *index = current;
    if (index != NULL) {
        index->holders++;
    }
    give();
    return index;
}

// Call with the lock held.
static void release_locked(aka_lib_index_t *index)
{
    if (index != NULL && --index->holders == 0) {
        aka_lib_index_free(index);
    }
}

static void release(aka_lib_index_t *index)
{
    take();
    release_locked(index);
    give();
}

// Call with the lock held. `index` (or NULL) becomes the one in use.
static void install_locked(aka_lib_index_t *index)
{
    release_locked(current);
    current = index;
    if (index != NULL) {
        index->holders = 1;
    }
}

// Loads the index of the card. True if the card needs a scan instead.
static bool load_index(void)
{
    aka_lib_index_t *held = acquire();
    release(held);
    if (held != NULL || !aka_sd_is_mounted()) {
        return false;
    }
    aka_lib_index_t *index = NULL;
    const esp_err_t err = aka_lib_index_read(INDEX_PATH, &index);
    switch (err) {
    case ESP_OK:
        take();
        if (current == NULL && aka_sd_is_mounted()) {
            ESP_LOGI(AKA_LIB_TAG, "loaded tracks=%" PRIu32, index->header->track_count);
            install_locked(index);
        } else {
            aka_lib_index_free(index);
        }
        give();
        return false;
    case ESP_ERR_NOT_FOUND: ESP_LOGI(AKA_LIB_TAG, "no index"); break;
    case ESP_ERR_INVALID_VERSION: ESP_LOGW(AKA_LIB_TAG, "index version mismatch"); break;
    case ESP_ERR_INVALID_CRC: ESP_LOGW(AKA_LIB_TAG, "index corrupt"); break;
    default:
        ESP_LOGE(AKA_LIB_TAG, "index load rc=%s", esp_err_to_name(err));
        if (err == ESP_ERR_NO_MEM) {
            return false; // a scan would need more
        }
        break;
    }
    return aka_sd_is_mounted();
}

// ---- scanning ----

static bool cancelled(void *ctx)
{
    (void)ctx;
    return atomic_load(&abort_scan) || !aka_sd_is_mounted();
}

static bool card_alive(void *ctx)
{
    vTaskDelay(pdMS_TO_TICKS(CARD_SETTLE_MS));
    return !cancelled(ctx);
}

static void pause_now_and_then(void *ctx)
{
    int64_t *since = ctx;
    if (esp_timer_get_time() - *since >= PAUSE_EVERY_US) {
        vTaskDelay(PAUSE_TICKS);
        *since = esp_timer_get_time();
    }
}

// The result is installed only if nothing stopped the scan meanwhile.
static void run_scan(void)
{
    int64_t paused_at = esp_timer_get_time();
    const aka_lib_scan_hooks_t hooks = {.cancelled = cancelled,
                                        .card_alive = card_alive,
                                        .pause = pause_now_and_then,
                                        .ctx = &paused_at};
    aka_lib_index_t *previous = acquire();
    aka_lib_index_t *index = NULL;
    esp_err_t err = aka_lib_scan(AKA_SD_MOUNT_POINT, previous, &hooks, &index);

    take();
    release_locked(previous);
    if (err == ESP_OK && cancelled(NULL)) {
        aka_lib_index_free(index);
        err = ESP_ERR_INVALID_STATE;
    } else if (err == ESP_OK) {
        install_locked(index);
    }
    scanning = false;
    last_scan = err;
    give();
}

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        take();
        uint32_t jobs = pending;
        pending = 0;
        if (jobs == 0) {
            worker_running = false;
            give();
            break;
        }
        // From here on, a clear or a card event stops these jobs.
        atomic_store(&abort_scan, false);
        give();
        if ((jobs & JOB_LOAD) != 0 && load_index()) {
            jobs |= JOB_SCAN;
        }
        if ((jobs & JOB_SCAN) != 0) {
            take();
            pending &= ~JOB_SCAN; // asked for again during the load: this is it
            scanning = !atomic_load(&abort_scan); // stopped during the load
            if (!scanning) {
                last_scan = ESP_ERR_INVALID_STATE;
            }
            const bool start = scanning;
            give();
            if (start) {
                run_scan();
            }
        }
    }
    vTaskDeleteWithCaps(NULL); // frees the stack, which vTaskDelete() would leak
}

// Call with the lock held.
static esp_err_t request_locked(uint32_t job)
{
    pending |= job;
    if (worker_running) {
        return ESP_OK;
    }
    // Stack in PSRAM: a scan writes the card, never flash.
    if (xTaskCreatePinnedToCoreWithCaps(worker, "library", TASK_STACK_BYTES, NULL, TASK_PRIORITY,
                                        NULL, TASK_CORE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        pending &= ~job;
        ESP_LOGE(AKA_LIB_TAG, "cannot start the library task");
        return ESP_ERR_NO_MEM;
    }
    worker_running = true;
    return ESP_OK;
}

// ---- API ----

esp_err_t aka_library_scan_start(void)
{
    if (!aka_sd_is_mounted()) {
        return ESP_ERR_NOT_FOUND;
    }
    take();
    const esp_err_t err = scanning ? ESP_OK : request_locked(JOB_SCAN);
    give();
    return err;
}

esp_err_t aka_library_scan_wait(void)
{
    for (;;) {
        take();
        const bool busy = scanning || (pending & JOB_SCAN) != 0;
        const esp_err_t result = last_scan;
        give();
        if (!busy) {
            return result;
        }
        vTaskDelay(pdMS_TO_TICKS(BUSY_POLL_MS));
    }
}

static void log_query(const char *name, size_t results, int64_t started)
{
    ESP_LOGI(AKA_LIB_TAG, "query=%s results=%u ms=%u", name, (unsigned)results,
             (unsigned)((esp_timer_get_time() - started) / US_PER_MS));
}

esp_err_t aka_library_query(const aka_library_query_t *query, aka_library_item_t *items,
                            size_t max_items, aka_library_result_t *result)
{
    static const char *const names[] = {
        [AKA_LIBRARY_ARTISTS] = "artists", [AKA_LIBRARY_ALBUMS] = "albums",
        [AKA_LIBRARY_TRACKS] = "tracks",   [AKA_LIBRARY_GENRES] = "genres",
        [AKA_LIBRARY_FOLDER] = "folder",   [AKA_LIBRARY_SEARCH] = "search",
    };
    if (query == NULL || result == NULL || (items == NULL && max_items > 0)
        || (unsigned)query->kind >= sizeof(names) / sizeof(names[0])) {
        return ESP_ERR_INVALID_ARG;
    }
    *result = (aka_library_result_t){0};
    const int64_t started = esp_timer_get_time();
    aka_lib_index_t *index = acquire();
    if (index == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = aka_lib_run_query(index, AKA_SD_MOUNT_POINT, query, items, max_items,
                                            result);
    release(index);
    if (err == ESP_OK) {
        log_query(names[query->kind], result->count, started);
    }
    return err;
}

esp_err_t aka_library_letter(const aka_library_query_t *query, size_t at, int step,
                             aka_library_letter_t *out)
{
    if (query == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = (aka_library_letter_t){0};
    const int64_t started = esp_timer_get_time();
    aka_lib_index_t *index = acquire();
    if (index == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = aka_lib_run_letter(index, query, at, step, out);
    release(index);
    if (err == ESP_OK) {
        ESP_LOGI(AKA_LIB_TAG, "letter=%s at=%u ms=%u", out->letter, (unsigned)out->index,
                 (unsigned)((esp_timer_get_time() - started) / US_PER_MS));
    }
    return err;
}

esp_err_t aka_library_get_stats(aka_library_stats_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const int64_t started = esp_timer_get_time();
    take();
    *out = (aka_library_stats_t){.loaded = current != NULL, .scanning = scanning};
    if (current != NULL) {
        out->tracks = current->header->track_count;
        out->albums = current->header->album_count;
        out->artists = current->header->artist_count;
        out->genres = current->header->genre_count;
        out->folders = current->header->folder_count;
        out->memory_bytes = current->memory_bytes;
    }
    give();
    log_query("stats", 1, started);
    return ESP_OK;
}

// Returns with the lock held and no load or scan running or wanted.
static void stop_jobs(void)
{
    take();
    pending = 0;
    atomic_store(&abort_scan, true);
    while (worker_running) {
        give();
        vTaskDelay(pdMS_TO_TICKS(BUSY_POLL_MS));
        take();
    }
}

static bool delete_file(const char *path)
{
    if (unlink(path) == 0 || errno == ENOENT) {
        return true;
    }
    ESP_LOGE(AKA_LIB_TAG, "delete errno=%d", errno);
    return false;
}

esp_err_t aka_library_clear(void)
{
    const int64_t started = esp_timer_get_time();
    stop_jobs();
    const bool deleted = aka_sd_is_mounted() && delete_file(INDEX_PATH) && delete_file(TEMP_PATH);
    install_locked(NULL);
    give();
    if (!deleted) {
        return ESP_FAIL;
    }
    log_query("clear", 0, started);
    return ESP_OK;
}

// ---- boot and card events ----

static void on_card(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    take();
    // Whatever is loaded or running belongs to the card from before. A new mount
    // counts too: aka_sd_unmount() posts no event, so the card may be another.
    if ((pending & JOB_SCAN) != 0) {
        last_scan = ESP_ERR_INVALID_STATE; // for who waits for it
    }
    pending = 0;
    atomic_store(&abort_scan, true);
    install_locked(NULL);
    if (id == AKA_EVENT_SD_MOUNTED) {
        (void)request_locked(JOB_LOAD); // logs its own failure
    }
    give();
}

static esp_err_t setup(void)
{
    esp_err_t err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_SD_MOUNTED, on_card, NULL);
    if (err == ESP_OK) {
        err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_SD_REMOVED, on_card, NULL);
    }
    if (err != ESP_OK) {
        ESP_LOGE(AKA_LIB_TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    return err;
}

// Loads here, not in the task, so that queries work from "boot ok" on. A card
// without a usable index is scanned in the background.
static esp_err_t boot_load(void)
{
    if (!load_index()) {
        return ESP_OK;
    }
    take();
    const esp_err_t err = request_locked(JOB_SCAN);
    give();
    return err;
}

// Two modules, so that the log shows how long the load took: the time from
// "core: module aka_library init" to "lib: loaded".
AKA_MODULE(aka_library, setup, MODULE_PRIORITY);
AKA_MODULE(aka_library_load, boot_load, MODULE_PRIORITY);
