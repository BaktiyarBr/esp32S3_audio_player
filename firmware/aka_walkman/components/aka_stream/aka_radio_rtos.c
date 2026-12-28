// The radio on the board: the mode "netclient:radio", the task that runs
// aka_radio_core.c, its session, and the calls that ask it for something.
#include <stdatomic.h>
#include <string.h>

#include "aka_dsp.h"
#include "aka_mode.h"
#include "aka_player.h"
#include "aka_radio_core.h"
#include "aka_ui.h"
#include "aka_wifi.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define TAG AKA_RADIO_TAG
#define TASK_CORE 0
#define TASK_PRIORITY 3
#define TASK_STACK_BYTES (8 * 1024) // the card, and the player's calls
#define STEP_MS 100
#define PAUSED_STEP_MS 500 // to notice another source
#define PLAY_STALE_MS 10000 // the mode did not come: forget the wish
#define QUEUE_LENGTH 8
#define QUIT_WAIT_MS 4500 // within the mode manager's patience
#define SEND_WAIT_MS 50
#define US_PER_MS 1000
#define WIFI_REASON "radio"

static StaticQueue_t queue_memory;
static uint8_t queue_items[QUEUE_LENGTH * sizeof(aka_radio_cmd_t)];
static QueueHandle_t queue;
static atomic_bool running; // the task is there
static atomic_bool wifi_held;
static atomic_int current = -1;
static aka_session_t *session; // the radio task's

// Before any module runs: the mode may be asked for at boot.
__attribute__((constructor)) static void create_queue(void)
{
    queue = xQueueCreateStatic(QUEUE_LENGTH, sizeof(aka_radio_cmd_t), queue_items, &queue_memory);
}

// ---------------- what aka_radio_core.h asks for ----------------

uint32_t aka_radio_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

void *aka_radio_port_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_radio_port_free(void *memory)
{
    heap_caps_free(memory);
}

const char *aka_radio_port_list_path(void)
{
    return AKA_RADIO_STATIONS_FILE;
}

void aka_radio_port_wifi(bool wanted)
{
    if (atomic_exchange(&wifi_held, wanted) == wanted) {
        return;
    }
    const esp_err_t err = wanted ? aka_wifi_acquire(WIFI_REASON) : aka_wifi_release(WIFI_REASON);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi rc=%s", esp_err_to_name(err));
    }
}

bool aka_radio_port_wifi_up(void)
{
    return aka_wifi_is_up();
}

esp_err_t aka_radio_port_play(aka_src_t *src, const char *hint, const aka_session_info_t *info)
{
    return aka_player_play_src(src, hint, info);
}

void aka_radio_port_stop_player(void)
{
    const esp_err_t err = aka_player_stop();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "stop rc=%s", esp_err_to_name(err));
    }
}

void aka_radio_port_resume_player(void)
{
    const esp_err_t err = aka_player_resume();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "resume rc=%s", esp_err_to_name(err));
    }
}

bool aka_radio_port_player_busy(void)
{
    char path[4]; // only whether there is something is asked
    return aka_player_current_path(path, sizeof(path)) != ESP_ERR_INVALID_STATE;
}

static esp_err_t ask(aka_radio_op_t op)
{
    const aka_radio_cmd_t command = {.op = op};
    return xQueueSend(queue, &command, pdMS_TO_TICKS(SEND_WAIT_MS)) == pdTRUE ? ESP_OK
                                                                              : ESP_ERR_TIMEOUT;
}

static esp_err_t session_toggle(void *ctx)
{
    (void)ctx;
    return ask(AKA_RADIO_TOGGLE);
}

static esp_err_t session_next(void *ctx)
{
    (void)ctx;
    return ask(AKA_RADIO_NEXT);
}

static esp_err_t session_prev(void *ctx)
{
    (void)ctx;
    return ask(AKA_RADIO_PREV);
}

// The player's own volume, as for the local player.
static esp_err_t session_volume(void *ctx, int percent)
{
    (void)ctx;
    return aka_dsp_set_volume(percent);
}

void aka_radio_port_session(const aka_session_info_t *info)
{
    static const aka_session_ops_t OPS = {.play_pause = session_toggle,
                                          .next = session_next,
                                          .prev = session_prev,
                                          .set_volume = session_volume};
    esp_err_t err = ESP_OK;
    const bool fresh = session == NULL;
    if (fresh) {
        err = aka_session_register(AKA_RADIO_SOURCE, &OPS, &session);
    }
    if (err == ESP_OK) {
        err = aka_session_publish(session, info);
    }
    // Once: whoever takes the screens later keeps them.
    if (err == ESP_OK && fresh) {
        err = aka_session_activate(session);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "session rc=%s", esp_err_to_name(err));
    }
}

void aka_radio_port_session_end(void)
{
    aka_session_unregister(session);
    session = NULL;
}

void aka_radio_port_toast(const char *text)
{
    const esp_err_t err = aka_ui_toast(text);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "toast rc=%s", esp_err_to_name(err));
    }
}

// ---------------- the task and the mode ----------------

static TickType_t step_wait(aka_radio_phase_t phase)
{
    if (phase == AKA_RADIO_IDLE) {
        return portMAX_DELAY;
    }
    return pdMS_TO_TICKS(phase == AKA_RADIO_PAUSED ? PAUSED_STEP_MS : STEP_MS);
}

static bool stale(const aka_radio_cmd_t *command)
{
    return command->op == AKA_RADIO_PLAY
           && aka_radio_port_now_ms() - command->asked_ms > PLAY_STALE_MS;
}

// Runs in the event task: only passes it on.
static void on_player_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    if (!atomic_load(&running)) {
        return;
    }
    const aka_radio_cmd_t command = {.op = id == AKA_EVENT_PLAY_PAUSED ? AKA_RADIO_PLAYER_PAUSED
                                           : id == AKA_EVENT_PLAY_STARTED
                                               ? AKA_RADIO_PLAYER_RESUMED
                                               : AKA_RADIO_PLAYER_FAILED};
    if (xQueueSend(queue, &command, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event lost");
    }
}

static void watch_player(void)
{
    static const int32_t IDS[] = {AKA_EVENT_PLAY_STARTED, AKA_EVENT_PLAY_PAUSED,
                                  AKA_EVENT_PLAY_ERROR};
    static bool watching; // the mode manager's task only
    for (size_t i = 0; !watching && i < sizeof(IDS) / sizeof(IDS[0]); i++) {
        const esp_err_t err = esp_event_handler_register(AKA_EVENT, IDS[i], on_player_event, NULL);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "event handler rc=%s", esp_err_to_name(err));
        }
    }
    watching = true;
}

static void radio_task(void *arg)
{
    (void)arg;
    for (;;) {
        const TickType_t wait = step_wait(aka_radio_core_phase());
        aka_radio_cmd_t command;
        if (xQueueReceive(queue, &command, wait) == pdTRUE && !stale(&command)) {
            aka_radio_core_command(&command);
            if (command.op == AKA_RADIO_QUIT) {
                break;
            }
        }
        aka_radio_core_step();
        atomic_store(&current, aka_radio_core_station());
    }
    atomic_store(&current, -1);
    ESP_LOGD(TAG, "task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&running, false);
    vTaskDeleteWithCaps(NULL);
}

static esp_err_t radio_start(void)
{
    if (atomic_load(&running)) {
        return ESP_ERR_INVALID_STATE;
    }
    // Held before the mode is announced, so that a Wi-Fi that is up stays up.
    aka_radio_cmd_t waiting;
    if (xQueuePeek(queue, &waiting, 0) == pdTRUE && waiting.op == AKA_RADIO_PLAY
        && !stale(&waiting)) {
        aka_radio_port_wifi(true);
    }
    watch_player();
    atomic_store(&running, true);
    if (xTaskCreatePinnedToCoreWithCaps(radio_task, "radio", TASK_STACK_BYTES, NULL, TASK_PRIORITY,
                                        NULL, TASK_CORE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        atomic_store(&running, false);
        aka_radio_port_wifi(false);
        xQueueReset(queue);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static esp_err_t radio_stop(void)
{
    xQueueReset(queue);
    const aka_radio_cmd_t quit = {.op = AKA_RADIO_QUIT};
    if (xQueueSendToFront(queue, &quit, pdMS_TO_TICKS(SEND_WAIT_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    for (int waited = 0; atomic_load(&running) && waited < QUIT_WAIT_MS; waited += STEP_MS) {
        vTaskDelay(pdMS_TO_TICKS(STEP_MS));
    }
    return atomic_load(&running) ? ESP_ERR_TIMEOUT : ESP_OK;
}

AKA_MODE_STACK(AKA_RADIO_MODE, radio_start, radio_stop,
               {.wifi = true, .ble_ok = true, .psram_mb = 2, .internal_kb = 20});

// ---------------- asking ----------------

esp_err_t aka_radio_play(size_t index)
{
    const bool there = strcmp(aka_mode_current(), AKA_RADIO_MODE) == 0;
    if (!there) {
        xQueueReset(queue); // only the latest wish is kept for the mode
    }
    const aka_radio_cmd_t command = {
        .op = AKA_RADIO_PLAY, .index = index, .asked_ms = aka_radio_port_now_ms()};
    if (xQueueSend(queue, &command, pdMS_TO_TICKS(SEND_WAIT_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    const esp_err_t err = there ? ESP_OK : aka_mode_request(AKA_RADIO_MODE);
    if (err != ESP_OK) {
        xQueueReset(queue);
    }
    return err;
}

esp_err_t aka_radio_stop(void)
{
    return atomic_load(&running) ? ask(AKA_RADIO_STOP) : ESP_OK;
}

int aka_radio_current(void)
{
    return atomic_load(&current);
}
