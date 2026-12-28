// The renderer on the board: the mode "dlna", its two tasks, and what they ask
// the rest of the player for. It also runs while the mode "airplay" (ticket
// 038) is on; only the mode's name is used for that.
//
//   task "dlna"       the sockets and the renderer's state; never blocks long
//   task "dlna_play"  the player and the stream, which may take seconds
//
// Both stacks are in PSRAM: neither task writes flash.
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_dlna_play.h"
#include "aka_dlna_priv.h"
#include "aka_dsp.h"
#include "aka_events.h"
#include "aka_mode.h"
#include "aka_module.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_wifi.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG "dlna"
#define WIFI_REASON "dlna"
#define TASK_CORE 0
#define NET_PRIORITY 4
#define NET_STACK_BYTES (8 * 1024)
#define PLAY_PRIORITY 3
#define PLAY_STACK_BYTES (12 * 1024) // a TLS handshake, and the player's calls
#define MODE_STACK_BYTES (4 * 1024)
#define MODULE_PRIORITY 610          // after the settings and the screens, before the modes
#define NET_STEP_MS 50
#define NET_DOWN_MS 500
#define PLAY_STEP_MS 100
#define NETWORK_CHECK_MS 1000
#define JOBS 4
#define NOTICES 8
#define NEWS 16
#define QUIT_WAIT_MS 4500 // within the mode manager's patience
#define US_PER_MS 1000
#define UDN_BYTES 48
#define SPIRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

// Who wants the renderer on.
#define HOLD_MODE 0x1u    // its own mode
#define HOLD_AIRPLAY 0x2u // the mode "airplay"

// The name control points show. Ticket 038 declares the same setting for
// AirPlay; where that is built in, it is its.
#ifndef CONFIG_AKA_AIRPLAY
AKA_SETTING(device_name, STRING, AKA_DLNA_NAME_DEFAULT, 1, AKA_DLNA_NAME_MAX - 1, 0);
#endif

typedef enum {
    NEWS_OPENED,
    NEWS_SOUGHT,
    NEWS_CLOSED,
    NEWS_PAUSED,
    NEWS_RESUMED,
    NEWS_TRACK, // the player went on to another track
} news_kind_t;

typedef struct {
    news_kind_t kind;
    unsigned play_id;
    int code;
    uint32_t duration_ms;
} news_t;

typedef struct {
    unsigned serial;
    bool ran_out;
} notice_t;

// Made when the renderer first starts, and kept.
static QueueHandle_t jobs;    // net task -> play task
static QueueHandle_t notices; // player task -> play task
static QueueHandle_t news;    // play task and events -> net task
static aka_dlna_play_t *play; // the play task's
static aka_dlna_job_t *taken; // the play task's: the job in hand

static SemaphoreHandle_t lock; // over holds, and starting and stopping
static StaticSemaphore_t lock_memory;
static unsigned holds;
static atomic_bool quitting;
static atomic_uint newest; // the play_id of the last job: older ones are stale
static atomic_int tasks; // of the two, how many run
static char name[AKA_DLNA_NAME_MAX] = AKA_DLNA_NAME_DEFAULT;
static char udn[UDN_BYTES];

const char *aka_dlna_name(void)
{
    return name;
}

static void read_name(void)
{
    char wanted[AKA_DLNA_NAME_MAX];
    if (aka_settings_get_str("device_name", wanted, sizeof(wanted)) == ESP_OK
        && wanted[0] != '\0') {
        snprintf(name, sizeof(name), "%s", wanted);
    }
}

// The same for the life of the board, without showing its hardware address.
static void make_udn(void)
{
    uint8_t mac[8] = {0};
    (void)esp_efuse_mac_get_default(mac);
    uint64_t hash = 0xcbf29ce484222325ULL; // FNV-1a
    for (size_t i = 0; i < 6; i++) {
        hash = (hash ^ mac[i]) * 0x100000001b3ULL;
    }
    snprintf(udn, sizeof(udn), "uuid:616b6100-646c-4e61-8000-%012" PRIx64,
             hash & 0xffffffffffffULL);
}

// ---------------- what the two tasks ask for ----------------

static void *take(size_t bytes)
{
    return heap_caps_malloc(bytes, SPIRAM);
}

static void give(void *memory)
{
    heap_caps_free(memory);
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

static void tell_net(news_kind_t kind, unsigned play_id, int code, uint32_t duration_ms)
{
    const news_t item = {
        .kind = kind, .play_id = play_id, .code = code, .duration_ms = duration_ms};
    if (xQueueSend(news, &item, 0) != pdTRUE) {
        ESP_LOGW(TAG, "news lost");
    }
}

static bool port_job(void *ctx, const aka_dlna_job_t *job)
{
    (void)ctx;
    atomic_store(&newest, job->play_id);
    // What waits has been overtaken by a new thing to play or a stop, and they
    // must not be lost because the queue is full of it.
    if (job->act == AKA_DLNA_DO_OPEN || job->act == AKA_DLNA_DO_STOP) {
        (void)xQueueReset(jobs);
    }
    return xQueueSend(jobs, job, 0) == pdTRUE;
}

static int port_volume(void *ctx)
{
    (void)ctx;
    return aka_dsp_volume();
}

static void port_set_volume(void *ctx, int percent)
{
    (void)ctx;
    (void)aka_dsp_set_volume(percent); // a failure is logged there
}

static bool port_position(void *ctx, uint32_t *position_ms, uint32_t *duration_ms)
{
    (void)ctx;
    // The net task's; too large for its stack.
    static EXT_RAM_BSS_ATTR aka_session_info_t info;
    if (aka_session_info(&info) != ESP_OK || strcmp(info.source, AKA_DLNA_SOURCE) != 0
        || info.state == AKA_SESSION_STOPPED) {
        return false;
    }
    *position_ms = info.position_ms;
    *duration_ms = info.duration_ms;
    return true;
}

static void on_opened(void *ctx, unsigned play_id, int code, uint32_t duration_ms)
{
    (void)ctx;
    tell_net(NEWS_OPENED, play_id, code, duration_ms);
}

static void on_sought(void *ctx, unsigned play_id, int code)
{
    (void)ctx;
    tell_net(NEWS_SOUGHT, play_id, code, 0);
}

static void on_closed(void *ctx, unsigned play_id)
{
    (void)ctx;
    tell_net(NEWS_CLOSED, play_id, 0, 0);
}

static bool overtaken(void *ctx, unsigned play_id)
{
    (void)ctx;
    return atomic_load(&quitting) || atomic_load(&newest) != play_id;
}

static void toast(void *ctx, const char *text)
{
    (void)ctx;
    const esp_err_t err = aka_ui_toast(text);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "toast rc=%s", esp_err_to_name(err));
    }
}

// In the player task.
static void let_go(void *ctx, unsigned serial, bool ran_out)
{
    (void)ctx;
    const notice_t notice = {.serial = serial, .ran_out = ran_out};
    if (notices != NULL && xQueueSend(notices, &notice, 0) != pdTRUE) {
        ESP_LOGW(TAG, "notice lost");
    }
}

// ---------------- the play task ----------------

static void take_notices(void)
{
    notice_t notice;
    while (xQueueReceive(notices, &notice, 0) == pdTRUE) {
        aka_dlna_play_let_go(play, notice.serial, notice.ran_out);
    }
}

static void play_task(void *arg)
{
    (void)arg;
    while (!atomic_load(&quitting)) {
        const bool work = xQueueReceive(jobs, taken, pdMS_TO_TICKS(PLAY_STEP_MS)) == pdTRUE;
        take_notices(); // before the job: a source that is gone is not stopped
        if (work && !atomic_load(&quitting)) {
            aka_dlna_play_job(play, taken);
        }
    }
    take_notices();
    aka_dlna_play_end(play);
    ESP_LOGD(TAG, "play task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_fetch_sub(&tasks, 1);
    vTaskDeleteWithCaps(NULL);
}

// ---------------- the net task ----------------

// The station's address and mask, if it has one.
static bool network(uint32_t *address, uint32_t *netmask)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip = {0};
    if (!aka_wifi_is_up() || netif == NULL || esp_netif_get_ip_info(netif, &ip) != ESP_OK
        || ip.ip.addr == 0) {
        return false;
    }
    *address = ip.ip.addr;
    *netmask = ip.netmask.addr;
    return true;
}

static void take_news(aka_dlna_t *dlna)
{
    static EXT_RAM_BSS_ATTR aka_session_info_t info; // this task's
    news_t item;
    while (xQueueReceive(news, &item, 0) == pdTRUE) {
        if (dlna == NULL) {
            continue;
        }
        switch (item.kind) {
        case NEWS_OPENED: aka_dlna_opened(dlna, item.play_id, item.code, item.duration_ms); break;
        case NEWS_SOUGHT: aka_dlna_sought(dlna, item.play_id, item.code); break;
        case NEWS_CLOSED: aka_dlna_closed(dlna, item.play_id); break;
        case NEWS_PAUSED: aka_dlna_paused(dlna, true); break;
        case NEWS_RESUMED: aka_dlna_paused(dlna, false); break;
        case NEWS_TRACK:
            // Another sound has the player: it starts at its user's volume.
            if (aka_session_info(&info) == ESP_OK && strcmp(info.source, AKA_DLNA_SOURCE) != 0) {
                aka_dlna_give_back(dlna);
            }
            break;
        }
    }
}

typedef struct {
    aka_dlna_t *dlna;
    uint32_t address; // that the server is open on; 0: it is not
    uint32_t netmask;
    uint32_t checked_ms;
} server_state_t;

// Opens the server when there is a network, and anew when it has changed or
// was away (the multicast group is then to be joined again).
static server_state_t follow_network(server_state_t state)
{
    if (state.checked_ms != 0 && now_ms() - state.checked_ms < NETWORK_CHECK_MS) {
        return state;
    }
    state.checked_ms = now_ms();
    uint32_t address = 0;
    uint32_t netmask = 0;
    if (!network(&address, &netmask)) {
        state.address = 0;
        return state;
    }
    if (address == state.address && netmask == state.netmask) {
        return state;
    }
    if (state.dlna != NULL) {
        if (!aka_dlna_network(state.dlna, address, netmask)) {
            ESP_LOGW(TAG, "server not opened");
            state.address = 0; // none open: tried again, after a sleep
            return state;
        }
    } else {
        const aka_dlna_config_t config = {.address = address,
                                          .netmask = netmask,
                                          .port = AKA_DLNA_PORT,
                                          .udn = udn,
                                          .name = name,
                                          .alloc = take,
                                          .release = give,
                                          .now_ms = now_ms,
                                          .random = esp_random};
        const aka_dlna_ports_t ports = {.job = port_job,
                                        .volume = port_volume,
                                        .set_volume = port_set_volume,
                                        .position = port_position};
        state.dlna = aka_dlna_open(&config, &ports);
        if (state.dlna == NULL) {
            ESP_LOGW(TAG, "server not opened");
            return state;
        }
    }
    state.address = address;
    state.netmask = netmask;
    ESP_LOGI(TAG, "ready port=%u free_int=%u largest=%u", (unsigned)aka_dlna_port(state.dlna),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    return state;
}

static void net_task(void *arg)
{
    (void)arg;
    server_state_t state = {0};
    while (!atomic_load(&quitting)) {
        state = follow_network(state);
        if (state.dlna != NULL && state.address != 0) {
            aka_dlna_step(state.dlna, NET_STEP_MS);
        } else {
            vTaskDelay(pdMS_TO_TICKS(NET_DOWN_MS));
        }
        take_news(state.dlna);
    }
    aka_dlna_close(state.dlna); // says goodbye, and gives the volume back
    ESP_LOGD(TAG, "net task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    ESP_LOGI(TAG, "off");
    atomic_fetch_sub(&tasks, 1);
    vTaskDeleteWithCaps(NULL);
}

// ---------------- on and off ----------------

static bool make_queues(void)
{
    static const aka_dlna_play_ports_t PORTS = {.opened = on_opened,
                                                .sought = on_sought,
                                                .closed = on_closed,
                                                .overtaken = overtaken,
                                                .toast = toast,
                                                .let_go = let_go,
                                                .now_ms = now_ms};
    if (play != NULL) {
        return true;
    }
    jobs = xQueueCreateWithCaps(JOBS, sizeof(aka_dlna_job_t), SPIRAM);
    notices = xQueueCreateWithCaps(NOTICES, sizeof(notice_t), SPIRAM);
    news = xQueueCreateWithCaps(NEWS, sizeof(news_t), SPIRAM);
    taken = take(sizeof(*taken));
    aka_dlna_play_t *made = take(sizeof(*made));
    if (jobs == NULL || notices == NULL || news == NULL || taken == NULL || made == NULL) {
        give(made); // what is there is kept for another try
        return false;
    }
    aka_dlna_play_init(made, &PORTS);
    play = made;
    return true;
}

static bool start_task(TaskFunction_t function, const char *task_name, uint32_t stack,
                       UBaseType_t priority)
{
    atomic_fetch_add(&tasks, 1);
    if (xTaskCreatePinnedToCoreWithCaps(function, task_name, stack, NULL, priority, NULL, TASK_CORE,
                                        SPIRAM)
        == pdPASS) {
        return true;
    }
    atomic_fetch_sub(&tasks, 1);
    return false;
}

// Waits for both tasks to be gone.
static bool ended(uint32_t wait_ms)
{
    for (uint32_t waited = 0; atomic_load(&tasks) > 0 && waited < wait_ms; waited += PLAY_STEP_MS) {
        vTaskDelay(pdMS_TO_TICKS(PLAY_STEP_MS));
    }
    return atomic_load(&tasks) == 0;
}

// Lock held.
static esp_err_t start(void)
{
    if (!ended(QUIT_WAIT_MS)) {
        return ESP_ERR_INVALID_STATE; // the last time has not ended
    }
    read_name();
    if (!make_queues()) {
        return ESP_ERR_NO_MEM;
    }
    xQueueReset(jobs);
    xQueueReset(notices);
    xQueueReset(news);
    atomic_store(&quitting, false);
    const esp_err_t err = aka_wifi_acquire(WIFI_REASON);
    if (err != ESP_OK) {
        return err;
    }
    if (!start_task(play_task, "dlna_play", PLAY_STACK_BYTES, PLAY_PRIORITY)
        || !start_task(net_task, "dlna", NET_STACK_BYTES, NET_PRIORITY)) {
        atomic_store(&quitting, true);
        (void)aka_wifi_release(WIFI_REASON);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static esp_err_t hold(unsigned who)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    const esp_err_t err = holds != 0 ? ESP_OK : start();
    if (err == ESP_OK) {
        holds |= who;
    }
    xSemaphoreGive(lock);
    return err;
}

// Waits `wait_ms` for the end; 0: only asks.
static esp_err_t drop(unsigned who, uint32_t wait_ms)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    const bool held = (holds & who) != 0;
    holds &= ~who;
    if (held && holds == 0) {
        atomic_store(&quitting, true);
        const esp_err_t released = aka_wifi_release(WIFI_REASON);
        if (released != ESP_OK) {
            ESP_LOGW(TAG, "wifi rc=%s", esp_err_to_name(released));
        }
        if (wait_ms > 0 && !ended(wait_ms)) {
            err = ESP_ERR_TIMEOUT;
        }
    }
    xSemaphoreGive(lock);
    return err;
}

static esp_err_t mode_start(void)
{
    return hold(HOLD_MODE);
}

static esp_err_t mode_stop(void)
{
    return drop(HOLD_MODE, QUIT_WAIT_MS);
}

AKA_MODE_STACK(AKA_DLNA_MODE, mode_start, mode_stop,
               {.wifi = true, .ble_ok = true, .psram_mb = 2, .internal_kb = 20});

// ---------------- events ----------------

// The mode "airplay" has the renderer beside it. Starting and stopping is done
// by a task of its own: the event task's stack is small, and it must not wait.
// It looks at the mode as it is by then, so quick changes settle right.
static void follow_airplay(void *arg)
{
    (void)arg;
    if (strcmp(aka_mode_current(), "airplay") == 0) {
        const esp_err_t err = hold(HOLD_AIRPLAY);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "start rc=%s", esp_err_to_name(err));
            toast(NULL, err == ESP_ERR_NO_MEM ? "DLNA: not enough memory" : "DLNA did not start");
        }
    } else {
        (void)drop(HOLD_AIRPLAY, 0);
    }
    aka_ui_redraw(); // the DLNA screen says whether it is on
    vTaskDeleteWithCaps(NULL);
}

static void on_mode(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const aka_event_mode_t *change = data;
    if (strcmp(change->new_mode, "airplay") != 0 && strcmp(change->old_mode, "airplay") != 0) {
        return;
    }
    if (xTaskCreatePinnedToCoreWithCaps(follow_airplay, "dlna_mode", MODE_STACK_BYTES, NULL,
                                        PLAY_PRIORITY, NULL, TASK_CORE, SPIRAM)
        != pdPASS) {
        ESP_LOGE(TAG, "no memory");
    }
}

static void on_player(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    if (atomic_load(&tasks) == 0 || news == NULL) {
        return;
    }
    tell_net(id == AKA_EVENT_PLAY_PAUSED    ? NEWS_PAUSED
             : id == AKA_EVENT_PLAY_STARTED ? NEWS_RESUMED
                                            : NEWS_TRACK,
             0, 0, 0);
}

static esp_err_t dlna_init(void)
{
    static const int32_t PLAYER[] = {AKA_EVENT_PLAY_STARTED, AKA_EVENT_PLAY_PAUSED,
                                     AKA_EVENT_PLAY_TRACK_CHANGED};
    lock = xSemaphoreCreateMutexStatic(&lock_memory);
    make_udn();
    read_name(); // read once here, in a task that may read flash
    esp_err_t err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_MODE_CHANGED, on_mode, NULL);
    for (size_t i = 0; err == ESP_OK && i < sizeof(PLAYER) / sizeof(PLAYER[0]); i++) {
        err = esp_event_handler_register(AKA_EVENT, PLAYER[i], on_player, NULL);
    }
    return err;
}

AKA_MODULE(aka_dlna, dlna_init, MODULE_PRIORITY);
