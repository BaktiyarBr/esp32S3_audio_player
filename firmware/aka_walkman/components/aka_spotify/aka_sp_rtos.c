// The receiver on the board: the mode "netclient:spotify", the task that runs
// the core, the task that answers the Spotify app on the local network, the
// advertisement, the session and the events.
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

#include "aka_dsp.h"
#include "aka_events.h"
#include "aka_mode.h"
#include "aka_module.h"
#include "aka_player.h"
#include "aka_sp_core.h"
#include "aka_sp_crypto.h"
#include "aka_sp_jpeg.h"
#include "aka_sp_mem.h"
#include "aka_sp_net.h"
#include "aka_sp_player.h"
#include "aka_sp_rtos.h"
#include "aka_sp_store.h"
#include "aka_sp_zeroconf.h"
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
#include "mdns.h"
#include "sdkconfig.h"
#if CONFIG_AKA_BLE
#include "aka_ble.h"
#endif

#define TAG "spotify"
#define DEVICE_NAME "aka_walkman"
#define WIFI_REASON "spotify"
#define SERVICE "_spotify-connect"
#define PROTOCOL "_tcp"
#define PORT 8095
#define TASK_CORE 0
#define TASK_PRIORITY 3
#define SESSION_STACK_BYTES (12 * 1024) // TLS, and the player's calls
#define SERVER_STACK_BYTES (8 * 1024)
#define STEP_MS 50
#define IDLE_MS 100
#define SERVE_MS 300
#define QUEUE_LENGTH 12
#define QUIT_WAIT_MS 4500 // within the mode manager's patience
#define PLAYER_WAIT_MS 1500
#define TOAST_LATER_US (800 * 1000) // after the mode manager's own message
#define RESTORE_PRIORITY 855        // after the settings, before the mode

typedef enum { CMD_EVENT, CMD_PLAYER, CMD_LOGIN, CMD_FORGET } kind_t;

typedef struct {
    kind_t kind;
    aka_sp_event_t event;
    uint32_t value;        // of the event, or the player's generation
    aka_sp_creds_t *creds; // of CMD_LOGIN, to be freed
} cmd_t;

static StaticQueue_t queue_memory;
static uint8_t queue_items[QUEUE_LENGTH * sizeof(cmd_t)];
static QueueHandle_t queue;
static atomic_bool session_running;
static atomic_bool server_running;
static atomic_bool quitting;
static atomic_bool wifi_held;
static atomic_int login_state = AKA_SP_LOGGED_OUT;
static aka_session_t *session; // the session task's
static bool shown;             // the session is the active one
static aka_sp_identity_t *identity;

__attribute__((constructor)) static void create_queue(void)
{
    queue = xQueueCreateStatic(QUEUE_LENGTH, sizeof(cmd_t), queue_items, &queue_memory);
}

static bool bluetooth_on(void)
{
#if CONFIG_AKA_BLE
    return aka_ble_state() != AKA_BLE_OFF;
#else
    return false;
#endif
}

static void toast(const char *text)
{
    const esp_err_t err = aka_ui_toast(text);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "toast rc=%s", esp_err_to_name(err));
    }
}

static esp_err_t post(const cmd_t *command)
{
    return xQueueSend(queue, command, pdMS_TO_TICKS(20)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t post_event(aka_sp_event_t event, uint32_t value)
{
    const cmd_t command = {.kind = CMD_EVENT, .event = event, .value = value};
    return post(&command);
}

// Drops what waits, and frees what it holds.
static void drain(void)
{
    cmd_t command;
    while (xQueueReceive(queue, &command, 0) == pdTRUE) {
        if (command.kind == CMD_LOGIN && command.creds != NULL) {
            memset(command.creds, 0, sizeof(*command.creds));
            free(command.creds);
        }
    }
}

// ---------------- the port ----------------

static uint32_t port_now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static int64_t port_unix_ms(void *ctx)
{
    (void)ctx;
    struct timeval now = {0};
    gettimeofday(&now, NULL);
    return (int64_t)now.tv_sec * 1000 + now.tv_usec / 1000;
}

static bool port_connect(void *ctx, const char *host, aka_sp_io_t *io)
{
    (void)ctx;
    return aka_sp_net_connect(host, io);
}

static void port_disconnect(void *ctx)
{
    (void)ctx;
    aka_sp_net_disconnect();
}

static bool port_https(void *ctx, const aka_sp_https_t *request, int *status, uint8_t *out,
                       size_t size, size_t *len)
{
    (void)ctx;
    return aka_sp_net_https(request, status, out, size, len);
}

static aka_sp_play_result_t port_play(void *ctx, const char *url,
                                      const uint8_t key[AKA_SP_KEY_BYTES],
                                      const aka_session_info_t *info, uint32_t position_ms,
                                      aka_sp_may_start_fn may_start, void *arg)
{
    return bluetooth_on() ? AKA_SP_PLAY_BLOCKED
                          : aka_sp_player_play(ctx, url, key, info, position_ms, may_start, arg);
}

static esp_err_t session_toggle(void *ctx)
{
    (void)ctx;
    // At once while the player has the track, even with the session task held up
    // by a connection: the player's event tells the core.
    return aka_sp_player_toggle() ? ESP_OK : post_event(AKA_SP_EVENT_PLAY_PAUSE, 0);
}

static esp_err_t session_next(void *ctx)
{
    (void)ctx;
    return post_event(AKA_SP_EVENT_NEXT, 0);
}

static esp_err_t session_prev(void *ctx)
{
    (void)ctx;
    return post_event(AKA_SP_EVENT_PREV, 0);
}

static esp_err_t session_seek(void *ctx, uint32_t ms)
{
    (void)ctx;
    return post_event(AKA_SP_EVENT_SEEK, ms);
}

static esp_err_t session_volume(void *ctx, int percent)
{
    (void)ctx;
    // Set here and now: the core takes a level that it did not set as the user's.
    return percent >= 0 && percent <= 100 ? aka_dsp_set_volume(percent) : ESP_ERR_INVALID_ARG;
}

static void port_publish(void *ctx, const aka_session_info_t *info)
{
    (void)ctx;
    static const aka_session_ops_t OPS = {.play_pause = session_toggle,
                                          .next = session_next,
                                          .prev = session_prev,
                                          .seek = session_seek,
                                          .set_volume = session_volume};
    esp_err_t err = ESP_OK;
    if (info == NULL) {
        if (session != NULL && shown) {
            // The screens go back to the local player.
            aka_session_unregister(session);
            session = NULL;
            shown = false;
        }
        return;
    }
    if (session == NULL) {
        err = aka_session_register(AKA_SP_SOURCE, &OPS, &session);
    }
    if (err == ESP_OK) {
        err = aka_session_publish(session, info);
    }
    // Once per spell of playing: whoever takes the screens later keeps them.
    if (err == ESP_OK && !shown) {
        err = aka_session_activate(session);
        shown = err == ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "session rc=%s", esp_err_to_name(err));
    }
}

static void port_toast(void *ctx, const char *text)
{
    (void)ctx;
    toast(text);
}

static void port_save(void *ctx, const aka_sp_creds_t *creds)
{
    (void)ctx;
    aka_sp_store_save(creds);
}

static bool port_app_key(void *ctx, char *id, size_t id_size, char *secret, size_t secret_size)
{
    (void)ctx;
    return aka_sp_store_app_key(id, id_size, secret, secret_size);
}

static int port_volume(void *ctx)
{
    (void)ctx;
    return aka_dsp_volume();
}

static void port_set_volume(void *ctx, int level)
{
    (void)ctx;
    const esp_err_t err = aka_dsp_set_volume(level);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "volume rc=%s", esp_err_to_name(err));
    }
}

static bool port_cover(void *ctx, const uint8_t *jpeg, size_t len, uint8_t bits[AKA_SP_COVER_BYTES])
{
    (void)ctx;
    return aka_sp_jpeg_cover(jpeg, len, bits);
}

// Whether the player has a file of its own loaded, paused or not.
static bool local_file(void)
{
    char path[2]; // only whether there is one counts
    const esp_err_t err = aka_player_current_path(path, sizeof(path));
    return err == ESP_OK || err == ESP_ERR_INVALID_SIZE;
}

static void port_hush(void *ctx)
{
    (void)ctx;
    if (local_file()) {
        const esp_err_t err = aka_player_stop();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "stop rc=%s", esp_err_to_name(err));
        }
    }
}

static bool port_local_file(void *ctx)
{
    (void)ctx;
    return local_file();
}

static const aka_sp_port_t PORT_FNS = {
    .now_ms = port_now_ms,
    .unix_ms = port_unix_ms,
    .connect = port_connect,
    .disconnect = port_disconnect,
    .https = port_https,
    .play = port_play,
    .hush = port_hush,
    .local_file = port_local_file,
    .pause = aka_sp_player_pause,
    .seek = aka_sp_player_seek,
    .stop = aka_sp_player_stop,
    .position_ms = aka_sp_player_position_ms,
    .publish = port_publish,
    .toast = port_toast,
    .save = port_save,
    .app_key = port_app_key,
    .volume = port_volume,
    .set_volume = port_set_volume,
    .cover = port_cover,
};

// ---------------- events ----------------

// In the player task.
static void on_source(aka_sp_event_t event, uint32_t generation)
{
    const cmd_t command = {.kind = CMD_PLAYER, .event = event, .value = generation};
    if (atomic_load(&session_running) && xQueueSend(queue, &command, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event lost");
    }
}

// In the event task: only passes it on.
static void on_player_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    const cmd_t command = {.kind = CMD_EVENT,
                           .event = id == AKA_EVENT_PLAY_PAUSED ? AKA_SP_EVENT_PAUSED
                                                                : AKA_SP_EVENT_RESUMED};
    if (atomic_load(&session_running) && xQueueSend(queue, &command, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event lost");
    }
}

static void watch_player(void)
{
    static const int32_t IDS[] = {AKA_EVENT_PLAY_STARTED, AKA_EVENT_PLAY_PAUSED};
    static bool watching; // the mode manager's task only
    for (size_t i = 0; !watching && i < sizeof(IDS) / sizeof(IDS[0]); i++) {
        const esp_err_t err = esp_event_handler_register(AKA_EVENT, IDS[i], on_player_event, NULL);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "event handler rc=%s", esp_err_to_name(err));
        }
    }
    watching = true;
}

// ---------------- the session task ----------------

// What the player says about a file of its own is not about our track: its start
// means that it has taken over, its pause nothing.
static void player_event(aka_sp_core_t *core, aka_sp_event_t event, uint32_t value)
{
    const bool told = event == AKA_SP_EVENT_PAUSED || event == AKA_SP_EVENT_RESUMED;
    if (told && local_file()) {
        if (event == AKA_SP_EVENT_PAUSED) {
            return;
        }
        event = AKA_SP_EVENT_LOCAL;
    }
    aka_sp_core_event(core, event, value);
}

static void take(aka_sp_core_t *core, const cmd_t *command)
{
    switch (command->kind) {
    case CMD_EVENT: player_event(core, command->event, command->value); break;
    case CMD_PLAYER:
        if (aka_sp_player_current(command->value)) {
            aka_sp_core_event(core, command->event, 0);
        }
        break;
    case CMD_LOGIN:
        aka_sp_core_login(core, command->creds);
        memset(command->creds, 0, sizeof(*command->creds));
        free(command->creds);
        break;
    case CMD_FORGET: aka_sp_core_forget(core); break;
    }
}

static void run(aka_sp_core_t *core)
{
    aka_sp_creds_t *kept = aka_sp_malloc(sizeof(*kept));
    if (kept != NULL && aka_sp_store_load(kept)) {
        aka_sp_core_resume(core, kept);
    }
    if (kept != NULL) {
        memset(kept, 0, sizeof(*kept));
        free(kept);
    }
    int user = aka_sp_core_user_volume(core);
    aka_sp_store_set_volume(user);
    while (!atomic_load(&quitting)) {
        const bool online = aka_sp_core_state(core) == AKA_SP_ONLINE;
        cmd_t command;
        TickType_t wait = online ? 0 : pdMS_TO_TICKS(IDLE_MS);
        while (xQueueReceive(queue, &command, wait) == pdTRUE) {
            take(core, &command);
            wait = 0;
        }
        aka_sp_core_network(core, aka_wifi_is_up());
        if (bluetooth_on()) {
            aka_sp_core_event(core, AKA_SP_EVENT_BLOCKED, 0);
        }
        aka_sp_core_step(core, STEP_MS);
        atomic_store(&login_state, aka_sp_core_state(core));
        if (aka_sp_core_user_volume(core) != user) {
            user = aka_sp_core_user_volume(core);
            aka_sp_store_set_volume(user);
        }
    }
}

static void session_task(void *arg)
{
    aka_sp_core_t *core = arg;
    run(core);
    aka_sp_core_free(core); // stops what plays and gives the volume back
    aka_session_unregister(session);
    session = NULL;
    shown = false;
    if (!aka_sp_player_end(PLAYER_WAIT_MS)) {
        ESP_LOGW(TAG, "a download is still ending");
    }
    aka_sp_net_disconnect();
    aka_sp_store_set_volume(-1);
    atomic_store(&login_state, AKA_SP_LOGGED_OUT);
    ESP_LOGD(TAG, "session stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&session_running, false);
    vTaskDeleteWithCaps(NULL);
}

// ---------------- the server task ----------------

// Keeps the player visible while the network is there. aka_wifi takes mDNS down
// with the network, and the service with it.
static void advertise(bool *logged)
{
    static const mdns_txt_item_t TXT[] = {
        {"VERSION", "1.0"}, {"CPath", AKA_SP_ZC_PATH}, {"Stack", "SP"}};
    if (mdns_service_exists(SERVICE, PROTOCOL, NULL)) {
        return;
    }
    const esp_err_t err = mdns_service_add(NULL, SERVICE, PROTOCOL, PORT, (mdns_txt_item_t *)TXT,
                                           sizeof(TXT) / sizeof(TXT[0]));
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "advertising as %s", DEVICE_NAME);
        *logged = false;
    } else if (!*logged) {
        ESP_LOGW(TAG, "advertise rc=%s", esp_err_to_name(err));
        *logged = true;
    }
}

static void serve(int listener, char *request, aka_sp_creds_t *creds)
{
    if (!aka_sp_zc_serve(listener, identity, SERVE_MS, request, creds)) {
        return;
    }
    cmd_t command = {.kind = CMD_LOGIN, .creds = aka_sp_malloc(sizeof(*creds))};
    if (command.creds == NULL) {
        ESP_LOGW(TAG, "no memory for a login");
    } else {
        *command.creds = *creds;
        ESP_LOGI(TAG, "login received from the app");
        if (post(&command) != ESP_OK) {
            memset(command.creds, 0, sizeof(*command.creds));
            free(command.creds);
        }
    }
    memset(creds, 0, sizeof(*creds));
}

static void server_task(void *arg)
{
    (void)arg;
    bool keyed = false;
    char *request = aka_sp_malloc(AKA_SP_ZC_REQUEST_MAX);
    aka_sp_creds_t *creds = aka_sp_malloc(sizeof(*creds));
    int listener = -1;
    bool failed = false;
    while (request != NULL && creds != NULL && !atomic_load(&quitting)) {
        if (!aka_wifi_is_up()) {
            vTaskDelay(pdMS_TO_TICKS(SERVE_MS));
            continue;
        }
        if (!keyed) {
            // Only now: the radio is on, which makes the random numbers true ones.
            aka_sp_random(identity->secret, sizeof(identity->secret));
            aka_sp_dh_public(identity->secret, identity->public_key);
            keyed = true;
        }
        if (listener < 0) {
            uint16_t port = PORT;
            listener = aka_sp_zc_listen(&port);
            if (listener < 0) {
                vTaskDelay(pdMS_TO_TICKS(SERVE_MS));
                continue;
            }
        }
        advertise(&failed);
        serve(listener, request, creds);
    }
    if (listener >= 0) {
        close(listener);
    }
    if (mdns_service_exists(SERVICE, PROTOCOL, NULL)) {
        (void)mdns_service_remove(SERVICE, PROTOCOL);
    }
    free(request);
    free(creds);
    memset(identity, 0, sizeof(*identity));
    free(identity);
    identity = NULL;
    atomic_store(&server_running, false);
    vTaskDeleteWithCaps(NULL);
}

// ---------------- the mode ----------------

// The user's volume again, if a run of the mode ended without giving it back.
static void restore_volume(void)
{
    const int kept = aka_sp_store_volume();
    if (kept >= 0 && kept < aka_dsp_volume()) {
        port_set_volume(NULL, kept);
    }
}

static esp_err_t restore_init(void)
{
    if (aka_sp_store_volume() >= 0) {
        restore_volume();
        aka_sp_store_set_volume(-1);
    }
    return ESP_OK;
}

AKA_MODULE(aka_spotify, restore_init, RESTORE_PRIORITY);

static void wifi_hold(bool wanted)
{
    if (atomic_exchange(&wifi_held, wanted) == wanted) {
        return;
    }
    const esp_err_t err = wanted ? aka_wifi_acquire(WIFI_REASON) : aka_wifi_release(WIFI_REASON);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi rc=%s", esp_err_to_name(err));
    }
}

static void say_bluetooth(void *arg)
{
    (void)arg;
    toast("Spotify: turn Bluetooth off");
}

static esp_err_t refuse_for_bluetooth(void)
{
    static esp_timer_handle_t later;
    static const esp_timer_create_args_t ARGS = {.callback = say_bluetooth, .name = "sp_toast"};
    ESP_LOGW(TAG, "turn Bluetooth off: there is no memory for both");
    if (later != NULL || esp_timer_create(&ARGS, &later) == ESP_OK) {
        (void)esp_timer_stop(later);
        (void)esp_timer_start_once(later, TOAST_LATER_US);
    }
    return ESP_ERR_INVALID_STATE;
}

static bool start_tasks(aka_sp_core_t *core)
{
    atomic_store(&server_running, true);
    if (xTaskCreatePinnedToCoreWithCaps(server_task, "sp_server", SERVER_STACK_BYTES, NULL,
                                        TASK_PRIORITY, NULL, TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        atomic_store(&server_running, false);
        return false;
    }
    atomic_store(&session_running, true);
    if (xTaskCreatePinnedToCoreWithCaps(session_task, "sp_session", SESSION_STACK_BYTES, core,
                                        TASK_PRIORITY, NULL, TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        atomic_store(&session_running, false);
        atomic_store(&quitting, true); // ends the server
        return false;
    }
    return true;
}

static esp_err_t spotify_start(void)
{
    if (atomic_load(&session_running) || atomic_load(&server_running)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (bluetooth_on()) {
        return refuse_for_bluetooth();
    }
    identity = aka_sp_calloc(1, sizeof(*identity));
    if (identity == NULL) {
        return ESP_ERR_NO_MEM;
    }
    snprintf(identity->device_name, sizeof(identity->device_name), "%s", DEVICE_NAME);
    aka_sp_store_device_id(identity->device_id);
    atomic_store(&quitting, false);
    aka_sp_net_quit(false);
    aka_sp_zc_quit(false);
    aka_sp_player_start(on_source);
    restore_volume();
    aka_sp_core_t *core = aka_sp_core_new(&PORT_FNS, identity->device_id, DEVICE_NAME);
    if (core == NULL) {
        free(identity);
        identity = NULL;
        return ESP_ERR_NO_MEM;
    }
    watch_player();
    drain();
    wifi_hold(true);
    if (!start_tasks(core)) {
        // The server, if it started, frees the identity itself.
        if (!atomic_load(&server_running)) {
            free(identity);
            identity = NULL;
        }
        aka_sp_core_free(core);
        wifi_hold(false);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static esp_err_t spotify_stop(void)
{
    atomic_store(&quitting, true);
    aka_sp_net_quit(true);
    aka_sp_zc_quit(true);
    for (int waited = 0;
         (atomic_load(&session_running) || atomic_load(&server_running)) && waited < QUIT_WAIT_MS;
         waited += IDLE_MS) {
        vTaskDelay(pdMS_TO_TICKS(IDLE_MS));
    }
    wifi_hold(false);
    if (atomic_load(&session_running) || atomic_load(&server_running)) {
        return ESP_ERR_TIMEOUT;
    }
    drain();
    return ESP_OK;
}

AKA_MODE_STACK(AKA_SP_MODE, spotify_start, spotify_stop,
               {.wifi = true, .ble_ok = false, .psram_mb = 3, .internal_kb = 24});

// ---------------- the console ----------------

bool aka_sp_mode_state(aka_sp_state_t *state)
{
    *state = (aka_sp_state_t)atomic_load(&login_state);
    return atomic_load(&session_running);
}

void aka_sp_mode_forget(void)
{
    const cmd_t command = {.kind = CMD_FORGET};
    if (!atomic_load(&session_running) || post(&command) != ESP_OK) {
        aka_sp_store_save(NULL);
    }
}
