// The hardware side of the self-test, the system information and the recovery,
// and the task that runs them.
#include <stdio.h>
#include <stdlib.h>

#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
#include "aka_audio.h"
#include "aka_diag_priv.h"
#include "aka_events.h"
#include "aka_lcd.h"
#include "aka_module.h"
#include "aka_player.h"
#include "aka_screen_extra.h"
#include "aka_sd.h"
#include "aka_session.h"
#include "esp_app_desc.h"
#include "esp_cache.h"
#include "esp_chip_info.h"
#include "esp_event.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define RECORD_PRIORITY 1 // before anything that could crash
#define MODULE_PRIORITY 950 // features: the self-test sees everything started
// Below the UI and the audio: none of this is urgent enough to delay them.
#define TASK_PRIORITY 2
#define TASK_CORE 0
// Mounts a card and writes files. Internal: it erases flash.
#define TASK_STACK_BYTES 6144
#define QUEUE_LENGTH 8
#define TICK_MS 1000
#define BOOT_DELAY_MS 300      // the other modules finish meanwhile
#define GAUGE_WAIT_MS 1500     // the first reading takes a few milliseconds
#define GAUGE_POLL_MS 50
#define CARD_RETRY_MS 500      // a slow card gets a second look at boot
#define SAVE_RETRY_TICKS 60
#define PSRAM_TEST_BYTES (64 * 1024)
#define CACHE_ALIGN 64
#define BYTES_PER_MB (1024 * 1024)
#define US_PER_MS 1000
#define US_PER_S 1000000

static const char *TAG = "selftest";

typedef enum {
    MSG_FAULT,
    MSG_REFRESH,
} msg_type_t;

typedef struct {
    msg_type_t type;
    uint32_t at_ms;
} msg_t;

static QueueHandle_t queue;
static StaticSemaphore_t selftest_storage;
static SemaphoreHandle_t selftest_lock; // one self-test at a time
static StaticSemaphore_t space_storage;
static SemaphoreHandle_t space_lock; // one reading of the free space at a time
static portMUX_TYPE shared = portMUX_INITIALIZER_UNLOCKED;
static void (*watcher)(void);     // guarded by `shared`
static aka_diag_sysinfo_t latest; // and these two
static bool have_latest;

__attribute__((constructor)) static void create_locks(void)
{
    space_lock = xSemaphoreCreateMutexStatic(&space_storage);
    selftest_lock = xSemaphoreCreateMutexStatic(&selftest_storage);
}

uint32_t aka_diag_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

// ---------------- self-test ----------------

esp_err_t aka_diag_port_sd(void)
{
    if (aka_sd_is_mounted()) {
        return ESP_OK;
    }
    esp_err_t err = aka_sd_mount();
    if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) {
        vTaskDelay(pdMS_TO_TICKS(CARD_RETRY_MS));
        err = aka_sd_mount();
    }
    return err;
}

esp_err_t aka_diag_port_dac_id(uint32_t *id)
{
    uint8_t revision = 0;
    return cs43131_read_id(id, &revision);
}

aka_power_status_t aka_diag_port_power(void)
{
    const uint32_t started = aka_diag_port_now_ms();
    aka_power_status_t status = aka_power_status();
    // Without a battery there never is one.
    while (status.millivolts == 0 && aka_diag_port_now_ms() - started < GAUGE_WAIT_MS) {
        vTaskDelay(pdMS_TO_TICKS(GAUGE_POLL_MS));
        status = aka_power_status();
    }
    return status;
}

esp_err_t aka_diag_port_lcd(void)
{
    esp_err_t err = ESP_OK;
    return aka_diag_lcd_result(&err) ? err : aka_lcd_flush();
}

// Out of the cache and dropped from it, so that the next read is from the chip.
static bool flush_cache(void *ctx, volatile uint32_t *words, size_t count)
{
    (void)ctx;
    return esp_cache_msync((void *)words, count * sizeof(*words),
                           ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE)
           == ESP_OK;
}

esp_err_t aka_diag_port_psram(void)
{
    uint32_t *words = heap_caps_aligned_alloc(CACHE_ALIGN, PSRAM_TEST_BYTES,
                                              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (words == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const bool good = aka_diag_walking_bit(words, PSRAM_TEST_BYTES / sizeof(*words), flush_cache,
                                           NULL);
    heap_caps_free(words);
    return good ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

void aka_diag_selftest_show(void)
{
    xSemaphoreTake(selftest_lock, portMAX_DELAY);
    const aka_diag_report_t report = aka_diag_selftest_run();
    char line[AKA_DIAG_LINE_BYTES];
    aka_diag_selftest_format(&report, line, sizeof(line));
    const char *code = aka_diag_selftest_code(&report);
    if (code == NULL) {
        ESP_LOGI(TAG, "%s", line);
    } else {
        ESP_LOGE(TAG, "%s", line);
        aka_diag_port_show_error(code);
    }
    xSemaphoreGive(selftest_lock);
}

// ---------------- recovery ----------------

esp_err_t aka_diag_port_restart(void)
{
    // The DAC driver's volume, gain and DoP are put back by the restart itself,
    // before the output starts.
    return aka_audio_restart();
}

void aka_diag_port_stop(void)
{
    (void)aka_audio_quiesce(); // silent at once, whoever was playing
    const esp_err_t err = aka_player_stop();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "player stop rc=%s", esp_err_to_name(err));
    }
}

void aka_diag_port_show_error(const char *code)
{
    const esp_err_t err = aka_ui_error(code);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "error screen rc=%s", esp_err_to_name(err));
    }
}

// ---------------- system information ----------------

esp_err_t aka_diag_port_free_bytes(uint64_t *out)
{
    uint64_t total = 0;
    return esp_vfs_fat_info(AKA_SD_MOUNT_POINT, &total, out);
}

static int32_t sd_free_mb(void)
{
    if (!aka_sd_is_mounted()) {
        return AKA_DIAG_UNKNOWN;
    }
    xSemaphoreTake(space_lock, portMAX_DELAY);
    const int32_t free_mb = aka_diag_free_space_mb();
    xSemaphoreGive(space_lock);
    return free_mb;
}

static void fill_codec(aka_diag_sysinfo_t *out)
{
    snprintf(out->codec, sizeof(out->codec), "none");
    aka_session_info_t *session = malloc(sizeof(*session)); // too big for a stack
    if (session == NULL) {
        return;
    }
    if (aka_session_info(session) == ESP_OK && session->state != AKA_SESSION_STOPPED
        && session->format[0] != '\0') {
        snprintf(out->codec, sizeof(out->codec), "%.*s", (int)sizeof(out->codec) - 1,
                 session->format);
    }
    free(session);
}

static void fill_dac(aka_diag_sysinfo_t *out)
{
    static const char *const GAINS[] = {
        [AKA_CS43131_GAIN_LOW] = "low",
        [AKA_CS43131_GAIN_MID] = "mid",
        [AKA_CS43131_GAIN_HIGH] = "high",
    };
    aka_cs43131_port_lock();
    const cs43131_state_t dac = cs43131_state;
    aka_cs43131_port_unlock();
    out->dac_on = dac.on;
    out->rate = dac.rate;
    out->bits = dac.bits;
    out->volume_db = -(float)dac.volume_steps / 2.0f;
    out->gain = GAINS[dac.gain];
    bool present = false;
    out->headphones = dac.on && aka_cs43131_hp_present(&present) == ESP_OK && present;
}

void aka_diag_port_sysinfo(aka_diag_sysinfo_t *out)
{
    *out = (aka_diag_sysinfo_t){0};
    const esp_app_desc_t *app = esp_app_get_description();
    snprintf(out->fw, sizeof(out->fw), "%.*s", (int)sizeof(out->fw) - 1, app->version);
    snprintf(out->built, sizeof(out->built), "%.11s %.8s", app->date, app->time);
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    out->chip_major = (uint8_t)(chip.revision / 100);
    out->chip_minor = (uint8_t)(chip.revision % 100);
    uint32_t flash = 0;
    if (esp_flash_get_size(NULL, &flash) == ESP_OK) {
        out->flash_mb = flash / BYTES_PER_MB;
    }
    out->psram_mb = (uint32_t)(esp_psram_get_size() / BYTES_PER_MB);
    out->sd_free_mb = sd_free_mb();
    const aka_power_status_t power = aka_power_status();
    out->batt_mv = power.millivolts > 0 ? power.millivolts : AKA_DIAG_UNKNOWN;
    out->batt_pct = power.soc_percent >= 0 ? power.soc_percent : AKA_DIAG_UNKNOWN;
    out->uptime_s = (uint32_t)(esp_timer_get_time() / US_PER_S);
    fill_codec(out);
    fill_dac(out);
}

void aka_diag_sysinfo_watch(void (*changed)(void))
{
    portENTER_CRITICAL(&shared);
    watcher = changed;
    portEXIT_CRITICAL(&shared);
    const msg_t msg = {.type = MSG_REFRESH};
    if (changed != NULL && queue != NULL) {
        (void)xQueueSend(queue, &msg, 0); // else the next tick reads it
    }
}

bool aka_diag_sysinfo_get(aka_diag_sysinfo_t *out)
{
    portENTER_CRITICAL(&shared);
    const bool have = have_latest;
    if (have) {
        *out = latest;
    }
    portEXIT_CRITICAL(&shared);
    return have;
}

static void refresh(void)
{
    portENTER_CRITICAL(&shared);
    void (*changed)(void) = watcher;
    portEXIT_CRITICAL(&shared);
    if (changed == NULL) {
        return;
    }
    aka_diag_sysinfo_t info;
    aka_diag_port_sysinfo(&info);
    portENTER_CRITICAL(&shared);
    latest = info;
    have_latest = true;
    portEXIT_CRITICAL(&shared);
    changed();
}

// ---------------- the task ----------------

// Writes the pending crash file once a card is there. A failure is tried again
// after a minute or with another card.
static void save_crash_when_possible(void)
{
    static bool pending = true; // until seen otherwise
    static unsigned wait_ticks;
    if (!aka_sd_is_mounted()) {
        wait_ticks = 0;
        return;
    }
    if (!pending || (wait_ticks > 0 && --wait_ticks > 0)) {
        return;
    }
    if (!aka_diag_coredump_pending()) {
        pending = false; // a new one only comes with a restart
        return;
    }
    if (aka_diag_coredump_save(AKA_DIAG_CRASH_DIR) == ESP_OK) {
        pending = false;
    } else {
        ESP_LOGE("crash", "summary not written, kept in flash");
        wait_ticks = SAVE_RETRY_TICKS;
    }
}

static void diag_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(BOOT_DELAY_MS));
    save_crash_when_possible();
    aka_diag_selftest_show();
    ESP_LOGD(TAG, "stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    aka_diag_recover_t recover = {0};
    uint32_t ticked_ms = aka_diag_port_now_ms();
    for (;;) {
        msg_t msg;
        if (xQueueReceive(queue, &msg, pdMS_TO_TICKS(TICK_MS)) == pdTRUE) {
            if (msg.type == MSG_FAULT) {
                recover = aka_diag_recover(recover, msg.at_ms);
            } else {
                refresh();
            }
        }
        if (aka_diag_port_now_ms() - ticked_ms >= TICK_MS) {
            ticked_ms = aka_diag_port_now_ms();
            save_crash_when_possible();
            refresh();
        }
    }
}

static void on_card_mounted(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    aka_diag_free_space_new_card();
}

// Runs in the event task: the restart takes too long for it.
static void on_fault(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    const msg_t msg = {.type = MSG_FAULT, .at_ms = aka_diag_port_now_ms()};
    if (xQueueSend(queue, &msg, 0) != pdTRUE) {
        ESP_LOGE("recover", "fault lost");
    }
}

static esp_err_t record_init(void)
{
    aka_diag_coredump_boot();
    return ESP_OK;
}

static esp_err_t diag_init(void)
{
    queue = xQueueCreate(QUEUE_LENGTH, sizeof(msg_t));
    if (queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_AUDIO_FAULT, on_fault, NULL);
    if (err == ESP_OK) {
        err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_SD_MOUNTED, on_card_mounted, NULL);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    if (xTaskCreatePinnedToCore(diag_task, "diag", TASK_STACK_BYTES, NULL, TASK_PRIORITY, NULL,
                                TASK_CORE)
        != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return err;
}

AKA_MODULE(aka_diag_record, record_init, RECORD_PRIORITY);
AKA_MODULE(aka_diag, diag_init, MODULE_PRIORITY);
