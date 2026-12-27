// The task that talks to the services: decides when to send, switches Wi-Fi on
// for it in local mode, and gives it back. A request may take seconds, so this
// is not the task that watches the player. Its stack is in PSRAM: it must not
// write flash or NVS, and it does neither.
#include <string.h>

#include "aka_mode.h"
#include "aka_power.h"
#include "aka_scrobble_board.h"
#include "aka_scrobble_port.h"
#include "aka_scrobble_rule.h"
#include "aka_settings.h"
#include "aka_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG AKA_SCROBBLE_TAG
#define HOLD "scrobble"
#define TASK_STACK_BYTES (12 * 1024) // TLS's handshake
#define TASK_PRIORITY 1              // below everything that is heard or seen
#define TASK_CORE 0
#define US_PER_MS 1000
#define WIFI_WAIT_MS 40000
#define CLOCK_WAIT_MS 10000
#define POLL_MS 200
// Wi-Fi takes about 50 KB of internal memory. With less than this free it stays
// off, and the queue waits for the next half hour.
#define WIFI_INTERNAL_MIN_BYTES (60 * 1024)
// Auto-off counts from the last time Wi-Fi was on. With it set, and on battery,
// after this many times that left plays unsent Wi-Fi stays off until something
// plays again. External power holds auto-off anyway.
#define FRUITLESS_MAX 3
// Passes of one hold of Wi-Fi: enough for a full queue.
#define PASSES_MAX \
    (AKA_SCROBBLE_QUEUE_MAX / (AKA_SCROBBLE_PASS_BATCHES * AKA_SCROBBLE_BATCH_MAX) + 1)

// In PSRAM, filled anew for every pass.
typedef struct {
    aka_scrobble_config_t config;
    aka_scrobble_entry_t playing;
} work_t;

static TaskHandle_t task;
static work_t *work;
static aka_scrobble_state_t state;
static int64_t periodic_ms = AKA_SCROBBLE_PERIOD_MS;
static unsigned fruitless; // times Wi-Fi was switched on to no end, since a play
static StaticSemaphore_t playing_memory;
static SemaphoreHandle_t playing_lock;
static aka_scrobble_entry_t *playing; // behind playing_lock

static int64_t now_ms(void)
{
    return esp_timer_get_time() / US_PER_MS;
}

void aka_scrobble_net_notify(uint32_t bits)
{
    if (task != NULL) {
        (void)xTaskNotify(task, bits, eSetBits);
    }
}

void aka_scrobble_net_playing(const aka_scrobble_entry_t *entry)
{
    if (task == NULL) {
        return;
    }
    xSemaphoreTake(playing_lock, portMAX_DELAY);
    *playing = *entry;
    xSemaphoreGive(playing_lock);
    aka_scrobble_net_notify(AKA_SCROBBLE_NET_PLAYING);
}

static void tell_playing(void)
{
    if (!aka_wifi_is_up()) {
        return;
    }
    xSemaphoreTake(playing_lock, portMAX_DELAY);
    work->playing = *playing;
    xSemaphoreGive(playing_lock);
    aka_scrobble_now_playing(&work->config, &work->playing);
}

static bool wait_for_wifi(void)
{
    for (int waited = 0; waited < WIFI_WAIT_MS; waited += POLL_MS) {
        if (aka_wifi_is_up()) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
    return aka_wifi_is_up();
}

// The time comes from the network a moment after the address.
static void wait_for_clock(void)
{
    for (int waited = 0; waited < CLOCK_WAIT_MS && aka_scrobble_store_unix_now() == 0;
         waited += POLL_MS) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

// Nothing could be sent for want of Wi-Fi: no short retries, which would only
// run the radio down away from home. The next half hour, or Wi-Fi coming up.
static void later(unsigned services)
{
    aka_scrobble_forgive(&state, services);
    periodic_ms = now_ms() + AKA_SCROBBLE_PERIOD_MS;
}

static void submit(unsigned services)
{
    const size_t internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const bool was_up = aka_wifi_is_up();
    if (!was_up && internal < WIFI_INTERNAL_MIN_BYTES) {
        ESP_LOGW(TAG, "low memory, Wi-Fi left off heap_int=%u", (unsigned)internal);
        later(services);
        return;
    }
    const esp_err_t held = aka_wifi_acquire(HOLD);
    if (held != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi rc=%s", esp_err_to_name(held));
        later(services);
        return;
    }
    if (!wait_for_wifi()) {
        ESP_LOGW(TAG, "no Wi-Fi, later");
        later(services);
    } else {
        wait_for_clock();
        // A long queue goes out while Wi-Fi is held, not half an hour apart. A
        // service that fails drops out; the other one goes on.
        unsigned left = services;
        for (int pass = 0; pass < PASSES_MAX && left != 0; pass++) {
            const aka_scrobble_clock_t clock = aka_scrobble_store_clock();
            const aka_scrobble_outcome_t outcome = aka_scrobble_flush(
                aka_scrobble_store_queue(), &work->config, &state, left, &clock);
            left = outcome.more & ~outcome.failed;
        }
        if (!was_up) {
            fruitless = aka_scrobble_store_count() > 0 ? fruitless + 1 : 0;
        }
    }
    const esp_err_t released = aka_wifi_release(HOLD);
    if (released != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi release rc=%s", esp_err_to_name(released));
    }
}

static bool may_wake(void)
{
    const aka_charge_state_t charge = aka_power_status().state;
    int32_t autooff_min = 0;
    return fruitless < FRUITLESS_MAX || charge == AKA_CHARGE_CHARGING || charge == AKA_CHARGE_FULL
           || aka_settings_get_int("autooff", &autooff_min) != ESP_OK || autooff_min == 0;
}

static void step(uint32_t bits)
{
    if (bits
        & (AKA_SCROBBLE_NET_PLAYING | AKA_SCROBBLE_NET_FLUSH | AKA_SCROBBLE_NET_FORGIVE)) {
        fruitless = 0;
    }
    if (bits & AKA_SCROBBLE_NET_FORGIVE) {
        aka_scrobble_forgive(&state, AKA_SCROBBLE_LB | AKA_SCROBBLE_LASTFM);
    }
    aka_scrobble_store_config(&work->config);
    const unsigned configured = aka_scrobble_configured(&work->config);
    if (bits & AKA_SCROBBLE_NET_PLAYING) {
        tell_playing();
    }
    const bool forced = (bits & AKA_SCROBBLE_NET_FLUSH) != 0;
    const bool queued = configured != 0 && aka_scrobble_store_count() > 0;
    if (forced && configured == 0) {
        ESP_LOGW(TAG, "no service configured");
    } else if (forced && !queued) {
        ESP_LOGI(TAG, "queue empty");
    }
    const char *mode = aka_mode_current();
    const aka_scrobble_facts_t facts = {
        .now_ms = now_ms(),
        .wifi_up = aka_wifi_is_up(),
        .local_mode = mode != NULL && strcmp(mode, AKA_MODE_LOCAL) == 0,
        .queued = queued,
        .triggered = (bits & (AKA_SCROBBLE_NET_TRIGGER | AKA_SCROBBLE_NET_FORGIVE)) != 0,
        .forced = forced,
        .retry_due = aka_scrobble_retry_due(&state, configured, now_ms()),
        .may_wake = may_wake(),
        .configured = configured,
        .ready = aka_scrobble_ready(&state, configured, now_ms()),
    };
    const aka_scrobble_plan_t plan = aka_scrobble_plan(&facts, &periodic_ms);
    if (plan.services != 0) {
        submit(plan.services);
    }
    // The tokens are not kept longer than the pass.
    memset(&work->config, 0, sizeof(work->config));
}

static void net_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t bits = 0;
        (void)xTaskNotifyWait(0, UINT32_MAX, &bits, portMAX_DELAY);
        step(bits);
    }
}

static void on_tick(void *arg)
{
    (void)arg;
    aka_scrobble_net_notify(AKA_SCROBBLE_NET_TICK);
}

esp_err_t aka_scrobble_net_init(void)
{
    work = aka_scrobble_port_alloc(sizeof(*work));
    playing = aka_scrobble_port_alloc(sizeof(*playing));
    if (work == NULL || playing == NULL) {
        return ESP_ERR_NO_MEM;
    }
    playing_lock = xSemaphoreCreateMutexStatic(&playing_memory);
    if (xTaskCreatePinnedToCoreWithCaps(net_task, "scrobble_net", TASK_STACK_BYTES, NULL,
                                        TASK_PRIORITY, &task, TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        task = NULL;
        return ESP_ERR_NO_MEM;
    }
    // Not a tick timeout: esp_timer keeps real time through light sleep, in
    // which the tick stands still.
    const esp_timer_create_args_t args = {
        .callback = on_tick, .name = HOLD, .skip_unhandled_events = true};
    esp_timer_handle_t timer = NULL;
    esp_err_t err = esp_timer_create(&args, &timer);
    if (err == ESP_OK) {
        err = esp_timer_start_periodic(timer, (uint64_t)AKA_SCROBBLE_TICK_MS * US_PER_MS);
    }
    return err;
}
