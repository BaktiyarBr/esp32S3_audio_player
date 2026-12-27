// MPD on the board: the mode "netclient:mpd", the task that runs aka_mpd_core.c,
// its settings and session, and the calls that ask it for something.
#include <stdatomic.h>
#include <string.h>

#include "aka_dsp.h"
#include "aka_mode.h"
#include "aka_mpd_priv.h"
#include "aka_player.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_wifi.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG AKA_MPD_TAG
#define TASK_CORE 0
#define TASK_PRIORITY 3
#define TASK_STACK_BYTES (10 * 1024) // command lines and the player's calls
#define STEP_MS 100
#define QUEUE_LENGTH 8
#define QUIT_WAIT_MS 4500 // within the mode manager's patience
#define SEND_WAIT_MS 50
#define US_PER_MS 1000
#define WIFI_REASON "mpd"

AKA_SETTING(mpd_server, STRING, "", 0, AKA_MPD_SERVER_BYTES - 1, 0);
AKA_SETTING(mpd_stream, STRING, "", 0, AKA_STREAM_URL_MAX - 1, 0);
AKA_SETTING(mpd_password, STRING, "", 0, AKA_MPD_PASSWORD_BYTES - 1, AKA_SETTING_SECRET);

static StaticQueue_t queue_memory;
static uint8_t queue_items[QUEUE_LENGTH * sizeof(aka_mpd_cmd_t)];
static QueueHandle_t queue;
static StaticSemaphore_t mutex_memory;
static SemaphoreHandle_t mutex;
static atomic_bool running; // the task is there
static atomic_bool wifi_held;
static atomic_bool quitting; // the mode is being left
static atomic_uint latest_ticket;
static atomic_uint asked_at; // of that request
static aka_session_t *session; // the mpd task's

// Behind the mutex.
static EXT_RAM_BSS_ATTR aka_mpd_view_t view;
static aka_mpd_page_t *answer; // NULL while the mode is off
static uint32_t answered_ticket;
static bool answered_good;

// Before any module runs: the mode may be asked for at boot.
__attribute__((constructor)) static void create_queue(void)
{
    queue = xQueueCreateStatic(QUEUE_LENGTH, sizeof(aka_mpd_cmd_t), queue_items, &queue_memory);
    mutex = xSemaphoreCreateMutexStatic(&mutex_memory);
}

static void lock(void)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(mutex);
}

// ---------------- what aka_mpd_core.h asks for ----------------

uint32_t aka_mpd_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

bool aka_mpd_port_quitting(void)
{
    return atomic_load(&quitting);
}

void *aka_mpd_port_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_mpd_port_free(void *memory)
{
    heap_caps_free(memory);
}

static void setting(const char *key, char *out, size_t size)
{
    const esp_err_t err = aka_settings_get_str(key, out, size);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "setting %s rc=%s", key, esp_err_to_name(err));
        out[0] = '\0';
    }
}

void aka_mpd_port_settings(char server[AKA_MPD_SERVER_BYTES], char stream[AKA_STREAM_URL_MAX],
                           char password[AKA_MPD_PASSWORD_BYTES])
{
    setting("mpd_server", server, AKA_MPD_SERVER_BYTES);
    setting("mpd_stream", stream, AKA_STREAM_URL_MAX);
    setting("mpd_password", password, AKA_MPD_PASSWORD_BYTES);
}

void aka_mpd_port_wifi(bool wanted)
{
    if (atomic_exchange(&wifi_held, wanted) == wanted) {
        return;
    }
    const esp_err_t err =
        wanted ? aka_wifi_acquire(WIFI_REASON) : aka_wifi_release(WIFI_REASON);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi rc=%s", esp_err_to_name(err));
    }
}

bool aka_mpd_port_wifi_up(void)
{
    return aka_wifi_is_up();
}

void aka_mpd_port_busy(bool on)
{
    aka_wifi_streaming(on);
}

esp_err_t aka_mpd_port_play(aka_src_t *src, const char *hint, const aka_session_info_t *info)
{
    return aka_player_play_src(src, hint, info);
}

void aka_mpd_port_stop_player(void)
{
    const esp_err_t err = aka_player_stop();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "stop rc=%s", esp_err_to_name(err));
    }
}

void aka_mpd_port_resume_player(void)
{
    const esp_err_t err = aka_player_resume();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "resume rc=%s", esp_err_to_name(err));
    }
}

bool aka_mpd_port_player_busy(void)
{
    char path[4]; // only whether there is something is asked
    return aka_player_current_path(path, sizeof(path)) != ESP_ERR_INVALID_STATE;
}

static void drop_data(const aka_mpd_cmd_t *command)
{
    if (command->op == AKA_MPD_OP_BROWSE) {
        aka_mpd_port_page(command->value, NULL); // whoever waits for it
    }
    aka_mpd_port_free(command->data);
}

static void drain(void)
{
    aka_mpd_cmd_t command;
    while (xQueueReceive(queue, &command, 0) == pdTRUE) {
        drop_data(&command);
    }
}

// `data` is taken over.
static esp_err_t ask(aka_mpd_op_t op, uint32_t value, void *data)
{
    const bool there = atomic_load(&running);
    if (!there) {
        drain(); // only the latest wish is kept for the mode
    }
    const aka_mpd_cmd_t command = {
        .op = op, .value = value, .asked_ms = aka_mpd_port_now_ms(), .data = data};
    if (xQueueSend(queue, &command, pdMS_TO_TICKS(SEND_WAIT_MS)) != pdTRUE) {
        aka_mpd_port_free(data);
        return ESP_ERR_TIMEOUT;
    }
    const esp_err_t err = there ? ESP_OK : aka_mode_request(AKA_MPD_MODE);
    if (err != ESP_OK) {
        drain();
    }
    return err;
}

static esp_err_t session_toggle(void *ctx)
{
    (void)ctx;
    return ask(AKA_MPD_OP_TOGGLE, 0, NULL);
}

static esp_err_t session_next(void *ctx)
{
    (void)ctx;
    return ask(AKA_MPD_OP_NEXT, 0, NULL);
}

static esp_err_t session_prev(void *ctx)
{
    (void)ctx;
    return ask(AKA_MPD_OP_PREV, 0, NULL);
}

static esp_err_t session_seek(void *ctx, uint32_t ms)
{
    (void)ctx;
    return ask(AKA_MPD_OP_SEEK, ms, NULL);
}

// The player's own volume, as for the local player; the server's is left alone.
static esp_err_t session_volume(void *ctx, int percent)
{
    (void)ctx;
    return aka_dsp_set_volume(percent);
}

void aka_mpd_port_session(const aka_session_info_t *info)
{
    static const aka_session_ops_t OPS = {.play_pause = session_toggle,
                                          .next = session_next,
                                          .prev = session_prev,
                                          .seek = session_seek,
                                          .set_volume = session_volume};
    esp_err_t err = ESP_OK;
    const bool fresh = session == NULL;
    if (fresh) {
        err = aka_session_register(AKA_MPD_SOURCE, &OPS, &session);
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

void aka_mpd_port_session_end(void)
{
    aka_session_unregister(session);
    session = NULL;
}

void aka_mpd_port_toast(const char *text)
{
    const esp_err_t err = aka_ui_toast(text);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "toast rc=%s", esp_err_to_name(err));
    }
}

void aka_mpd_port_view(const aka_mpd_view_t *now)
{
    lock();
    view = *now;
    unlock();
}

void aka_mpd_port_page(uint32_t ticket, const aka_mpd_page_t *page)
{
    lock();
    answered_ticket = ticket;
    answered_good = page != NULL && answer != NULL;
    if (answered_good) {
        *answer = *page;
    }
    unlock();
    aka_ui_redraw();
}

uint32_t aka_mpd_port_latest_ticket(void)
{
    return atomic_load(&latest_ticket);
}

// ---------------- the task and the mode ----------------

// Runs in the event task: only passes it on.
static void on_player_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (!atomic_load(&running)) {
        return;
    }
    // The error of a queued file is not ours: our source is in no queue.
    if (id == AKA_EVENT_PLAY_ERROR && data != NULL
        && ((const aka_event_play_t *)data)->queue_index >= 0) {
        return;
    }
    const aka_mpd_cmd_t command = {
        .op = id == AKA_EVENT_PLAY_PAUSED    ? AKA_MPD_OP_PLAYER_PAUSED
              : id == AKA_EVENT_PLAY_STARTED ? AKA_MPD_OP_PLAYER_STARTED
                                             : AKA_MPD_OP_PLAYER_FAILED};
    if (xQueueSend(queue, &command, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event lost");
    }
}

// Runs in the event task: only passes it on.
static void on_setting(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const aka_event_setting_t *changed = data;
    if (!atomic_load(&running) || changed == NULL) {
        return;
    }
    const bool stream = strcmp(changed->key, "mpd_stream") == 0;
    if (!stream && strcmp(changed->key, "mpd_server") != 0
        && strcmp(changed->key, "mpd_password") != 0) {
        return;
    }
    const aka_mpd_cmd_t command = {
        .op = stream ? AKA_MPD_OP_STREAM_CHANGED : AKA_MPD_OP_SERVER_CHANGED};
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
        const esp_err_t err =
            esp_event_handler_register(AKA_EVENT, IDS[i], on_player_event, NULL);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "event handler rc=%s", esp_err_to_name(err));
        }
    }
    if (!watching) {
        const esp_err_t err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_SETTING_CHANGED,
                                                         on_setting, NULL);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "event handler rc=%s", esp_err_to_name(err));
        }
    }
    watching = true;
}

// Gives back the buffer of the answered pages.
static void forget_answer(void)
{
    lock();
    aka_mpd_page_t *old = answer;
    answer = NULL;
    unlock();
    aka_mpd_port_free(old);
}

static void mpd_task(void *arg)
{
    (void)arg;
    for (;;) {
        const TickType_t wait =
            aka_mpd_core_awake() ? pdMS_TO_TICKS(STEP_MS) : portMAX_DELAY;
        aka_mpd_cmd_t command;
        if (xQueueReceive(queue, &command, wait) == pdTRUE) {
            if (command.op == AKA_MPD_OP_QUIT) {
                break;
            }
            aka_mpd_core_command(&command);
        }
        aka_mpd_core_step();
    }
    aka_mpd_core_end();
    drain();
    forget_answer();
    ESP_LOGD(TAG, "task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&running, false);
    vTaskDeleteWithCaps(NULL);
}

static esp_err_t mpd_start(void)
{
    if (atomic_load(&running)) {
        return ESP_ERR_INVALID_STATE;
    }
    aka_mpd_page_t *page = aka_mpd_port_alloc(sizeof(*page));
    if (page == NULL || !aka_mpd_core_begin()) {
        aka_mpd_port_free(page);
        drain();
        return ESP_ERR_NO_MEM;
    }
    lock();
    answer = page;
    unlock();
    watch_player();
    atomic_store(&quitting, false);
    atomic_store(&running, true);
    if (xTaskCreatePinnedToCoreWithCaps(mpd_task, "mpd", TASK_STACK_BYTES, NULL, TASK_PRIORITY,
                                        NULL, TASK_CORE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        atomic_store(&running, false);
        aka_mpd_core_end();
        forget_answer();
        drain();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static esp_err_t mpd_stop(void)
{
    atomic_store(&quitting, true);
    drain();
    const aka_mpd_cmd_t quit = {.op = AKA_MPD_OP_QUIT};
    if (xQueueSendToFront(queue, &quit, pdMS_TO_TICKS(SEND_WAIT_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    for (int waited = 0; atomic_load(&running) && waited < QUIT_WAIT_MS; waited += STEP_MS) {
        vTaskDelay(pdMS_TO_TICKS(STEP_MS));
    }
    return atomic_load(&running) ? ESP_ERR_TIMEOUT : ESP_OK;
}

AKA_MODE_STACK(AKA_MPD_MODE, mpd_start, mpd_stop,
               {.wifi = true, .ble_ok = true, .psram_mb = 2, .internal_kb = 20});

// ---------------- asking ----------------

bool aka_mpd_rtos_running(void)
{
    return atomic_load(&running);
}

void aka_mpd_rtos_view(aka_mpd_view_t *out)
{
    lock();
    *out = view;
    unlock();
}

bool aka_mpd_connected(void)
{
    lock();
    const bool connected = atomic_load(&running) && view.connected;
    unlock();
    return connected;
}

esp_err_t aka_mpd_open(void)
{
    return atomic_load(&running) ? ask(AKA_MPD_OP_WAKE, 0, NULL)
                                 : aka_mode_request(AKA_MPD_MODE);
}

static void *copy_of(const void *data, size_t size)
{
    void *out = aka_mpd_port_alloc(size);
    if (out != NULL) {
        memcpy(out, data, size);
    }
    return out;
}

static esp_err_t ask_with(aka_mpd_op_t op, uint32_t value, const void *data, size_t size)
{
    void *copy = copy_of(data, size);
    return copy != NULL ? ask(op, value, copy) : ESP_ERR_NO_MEM;
}

static esp_err_t ask_uri(aka_mpd_op_t op, const char *uri)
{
    const size_t length = uri != NULL ? strnlen(uri, AKA_MPD_URI_BYTES) : 0;
    if (length == 0 || length >= AKA_MPD_URI_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    return ask_with(op, 0, uri, length + 1);
}

static void redraw(void *arg)
{
    (void)arg;
    aka_ui_redraw();
}

// The mode may be refused, and then nothing answers: the screen looks again
// once the wait is over, and finds that out.
static void look_again_later(void)
{
    static esp_timer_handle_t timer;
    const esp_timer_create_args_t args = {.callback = redraw, .name = "mpd"};
    esp_err_t err = timer != NULL ? ESP_OK : esp_timer_create(&args, &timer);
    if (err == ESP_OK) {
        (void)esp_timer_stop(timer); // an error only says it was not running
        err = esp_timer_start_once(timer,
                                   (AKA_MPD_BROWSE_WAIT_MS + STEP_MS) * (uint64_t)US_PER_MS);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "timer rc=%s", esp_err_to_name(err));
    }
}

esp_err_t aka_mpd_browse(const aka_mpd_query_t *query, uint32_t *ticket)
{
    if (query == NULL || ticket == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *ticket = atomic_fetch_add(&latest_ticket, 1) + 1;
    atomic_store(&asked_at, aka_mpd_port_now_ms());
    if (!atomic_load(&running)) {
        look_again_later();
    }
    return ask_with(AKA_MPD_OP_BROWSE, *ticket, query, sizeof(*query));
}

esp_err_t aka_mpd_page(uint32_t ticket, aka_mpd_page_t *page)
{
    if (page == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ESP_ERR_TIMEOUT;
    lock();
    if (ticket != atomic_load(&latest_ticket)) {
        err = ESP_ERR_NOT_FOUND;
    } else if (ticket == answered_ticket) {
        err = answered_good && answer != NULL ? ESP_OK : ESP_FAIL;
        if (err == ESP_OK) {
            *page = *answer;
        }
    }
    unlock();
    // A switch to the mode that was refused leaves nobody to answer.
    if (err == ESP_ERR_TIMEOUT && !atomic_load(&running)
        && aka_mpd_port_now_ms() - atomic_load(&asked_at) >= AKA_MPD_BROWSE_WAIT_MS) {
        err = ESP_FAIL;
    }
    return err;
}

esp_err_t aka_mpd_play(void)
{
    return ask(AKA_MPD_OP_PLAY, 0, NULL);
}

esp_err_t aka_mpd_play_pos(unsigned pos)
{
    return ask(AKA_MPD_OP_PLAY_POS, pos, NULL);
}

esp_err_t aka_mpd_play_id(int id)
{
    return id >= 0 ? ask(AKA_MPD_OP_PLAY_ID, (uint32_t)id, NULL) : ESP_ERR_INVALID_ARG;
}

esp_err_t aka_mpd_pause(void)
{
    return ask(AKA_MPD_OP_PAUSE, 0, NULL);
}

esp_err_t aka_mpd_stop(void)
{
    return ask(AKA_MPD_OP_STOP, 0, NULL);
}

esp_err_t aka_mpd_next(void)
{
    return ask(AKA_MPD_OP_NEXT, 0, NULL);
}

esp_err_t aka_mpd_prev(void)
{
    return ask(AKA_MPD_OP_PREV, 0, NULL);
}

esp_err_t aka_mpd_seek(uint32_t ms)
{
    return ask(AKA_MPD_OP_SEEK, ms, NULL);
}

esp_err_t aka_mpd_clear(void)
{
    return ask(AKA_MPD_OP_CLEAR, 0, NULL);
}

esp_err_t aka_mpd_add(const char *uri)
{
    return ask_uri(AKA_MPD_OP_ADD, uri);
}

esp_err_t aka_mpd_play_uri(const char *uri)
{
    return ask_uri(AKA_MPD_OP_PLAY_URI, uri);
}

esp_err_t aka_mpd_play_album(const aka_mpd_query_t *query, unsigned index)
{
    if (query == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return ask_with(AKA_MPD_OP_PLAY_ALBUM, index, query, sizeof(*query));
}
