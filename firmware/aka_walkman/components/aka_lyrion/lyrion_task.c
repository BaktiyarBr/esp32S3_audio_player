// The network and decoder tasks, and lyrion_port.h's calls that are not the
// sockets'. Both stacks are in PSRAM, so neither task may write flash or NVS.
#include "lyrion_task.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

#include "aka_dsp.h"
#include "aka_player.h"
#include "aka_shutdown.h"
#include "aka_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lyrion_decode.h"
#include "lyrion_net.h"
#include "lwip/dns.h"
#include "lwip/tcpip.h"
#include "lyrion_text.h"
#include "mdns.h"

#define RING_BYTES (1024 * 1024) // a power of two
#define NET_STACK_BYTES (8 * 1024)
#define DECODE_STACK_BYTES (32 * 1024) // as the player's: the hungrier decoders
#define NET_PRIORITY 5
#define NET_CORE 0
#define DECODE_PRIORITY 6 // as the player's, which is idle in this mode
#define DECODE_CORE 1
#define KEYS_MAX 16
#define POLL_MS 20
#define OFFLINE_MS 50
#define RETRY_MS 10000
#define FIND_MS 1000
#define RESOLVE_MS 5000
#define KEY_YIELD (-1)
#define SHUTDOWN_PRIORITY 0 // the settings are saved at 0
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

typedef struct {
    int key; // a lyrion_key_t, or KEY_YIELD
    int value;
} command_t;

typedef struct {
    char server[LYRION_HOST_MAX]; // the setting
    aka_session_t *session;
    void *ring_memory;
    void *chunk;
    void *net_memory;
    lyrion_ring_t ring;
    lyrion_net_t *net;
    lyrion_core_t core;
    TaskHandle_t net_task;
    TaskHandle_t decode_task;
    SemaphoreHandle_t net_done;
    SemaphoreHandle_t decode_done;
    atomic_bool stopping; // the network task
    atomic_bool decode_stopping;
} client_t;

static client_t *client; // NULL while the mode is off
static QueueHandle_t keys;
static StaticSemaphore_t lock_memory;
static SemaphoreHandle_t lock;

__attribute__((constructor)) static void create_lock(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_memory);
}

// ---------------- the port ----------------

uint32_t lyrion_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void lyrion_decode_port_lock(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

void lyrion_decode_port_unlock(void)
{
    xSemaphoreGive(lock);
}

void lyrion_decode_port_sleep(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) > 0 ? pdMS_TO_TICKS(ms) : 1);
}

static void wake_decoder(void)
{
    xTaskNotifyGive(client->decode_task);
}

void lyrion_port_take_output(void)
{
    const esp_err_t err = aka_player_stop();
    if (err != ESP_OK) {
        ESP_LOGW("lyrion", "player stop rc=%s", esp_err_to_name(err));
    }
    aka_session_activate(client->session);
}

void lyrion_port_decode_start(uint32_t serial, const lyrion_format_t *format)
{
    lyrion_decode_ask_start(serial, format);
    wake_decoder();
}

void lyrion_port_decode_stop(bool flush)
{
    lyrion_decode_ask_stop(flush);
    wake_decoder();
    while (!lyrion_decode_stopped()) {
        lyrion_decode_port_sleep(5);
    }
}

void lyrion_port_decode_pause(bool on)
{
    lyrion_decode_ask_pause(on);
}

void lyrion_port_decode_skip(uint32_t ms)
{
    lyrion_decode_ask_skip(ms);
}

void lyrion_port_decode_status(lyrion_decode_t *out)
{
    lyrion_decode_get(out);
}

int lyrion_port_volume(void)
{
    return aka_dsp_volume();
}

void lyrion_port_set_volume(int volume)
{
    (void)aka_dsp_set_volume(volume); // a failure is logged there
}

void lyrion_port_publish(const aka_session_info_t *info)
{
    aka_session_publish(client->session, info);
}

// ---------------- finding the server ----------------

static bool find_by_mdns(lyrion_server_t *out)
{
    mdns_result_t *found = NULL;
    if (mdns_query_ptr("_slimproto", "_tcp", FIND_MS, 1, &found) != ESP_OK || found == NULL) {
        return false;
    }
    bool ok = false;
    for (const mdns_ip_addr_t *a = found->addr; a != NULL && !ok; a = a->next) {
        if (a->addr.type == ESP_IPADDR_TYPE_V4) {
            *out = (lyrion_server_t){.ip4 = a->addr.u_addr.ip4.addr,
                                     .port = found->port != 0 ? found->port : LYRION_PORT,
                                     .http_port = LYRION_HTTP_PORT};
            ok = true;
        }
    }
    mdns_query_results_free(found);
    return ok;
}

// The broadcast first: it is what Lyrion itself answers.
static bool discover(uint32_t wait_ms, lyrion_server_t *out)
{
    return lyrion_net_discover(wait_ms, out) || find_by_mdns(out);
}

bool lyrion_task_find(uint32_t wait_ms)
{
    lyrion_server_t server;
    return discover(wait_ms, &server);
}

static bool stopping(void)
{
    return atomic_load(&client->stopping);
}

// The resolver answers in lwIP's task, maybe long after it was given up on:
// hence nothing of the client's here.
static char asked[LYRION_HOST_MAX];
static atomic_uint_least32_t answer; // 0: none yet

static void answered(const char *name, const ip_addr_t *address, void *arg)
{
    (void)name;
    (void)arg;
    if (address != NULL && IP_IS_V4(address)) {
        atomic_store(&answer, ip_2_ip4(address)->addr);
    }
}

static void ask(void *arg)
{
    ip_addr_t known;
    if (dns_gethostbyname_addrtype(asked, &known, answered, arg, LWIP_DNS_ADDRTYPE_IPV4)
        == ERR_OK) {
        answered(asked, &known, arg);
    }
}

// An address, or a name of the network's (.local too). Gives up with the mode.
static bool resolve(const char *host, uint32_t *ip4)
{
    snprintf(asked, sizeof(asked), "%s", host);
    atomic_store(&answer, 0);
    if (tcpip_callback(ask, NULL) != ERR_OK) {
        return false;
    }
    for (uint32_t waited = 0; waited < RESOLVE_MS && atomic_load(&answer) == 0 && !stopping();
         waited += OFFLINE_MS) {
        vTaskDelay(pdMS_TO_TICKS(OFFLINE_MS));
    }
    *ip4 = atomic_load(&answer);
    return *ip4 != 0;
}

static bool find_server(lyrion_server_t *out)
{
    if (client->server[0] == '\0') {
        return discover(FIND_MS, out);
    }
    char host[LYRION_HOST_MAX];
    *out = (lyrion_server_t){.http_port = LYRION_HTTP_PORT};
    return lyrion_text_address(client->server, LYRION_PORT, host, &out->port)
           && resolve(host, &out->ip4);
}

// ---------------- the network task ----------------

static void handle_keys(uint32_t wait_ms)
{
    command_t command;
    TickType_t ticks = pdMS_TO_TICKS(wait_ms);
    while (xQueueReceive(keys, &command, ticks) == pdTRUE) {
        ticks = 0;
        if (command.key == KEY_YIELD) {
            lyrion_core_yield(&client->core);
            aka_session_activate(NULL); // the local player is what is heard
        } else {
            lyrion_core_key(&client->core, (lyrion_key_t)command.key, command.value);
        }
    }
}

static void offline(uint32_t ms)
{
    for (uint32_t waited = 0; waited < ms && !stopping(); waited += OFFLINE_MS) {
        handle_keys(OFFLINE_MS);
        lyrion_core_tick(&client->core);
    }
}

// Until the connection ends or the mode does.
static void serve(void)
{
    while (!stopping() && lyrion_net_poll(client->net, &client->core, POLL_MS)) {
        handle_keys(0);
        const uint32_t other = client->core.redirect_ip4;
        if (other != 0) {
            client->core.redirect_ip4 = 0;
            ESP_LOGW("lyrion", "server asks to move: not followed");
        }
    }
}

static void net_task(void *arg)
{
    (void)arg;
    // Said once: the mode can be on before Wi-Fi is, so the switch did not.
    bool told = client->server[0] != '\0';
    while (!stopping()) {
        lyrion_server_t server;
        if (!aka_wifi_is_up() || !find_server(&server)
            || !lyrion_net_connect(client->net, &server)) {
            if (!told && aka_wifi_is_up()) {
                told = true;
                ESP_LOGW("lyrion", "no server: none answers and setting lyrion_server is empty");
            }
            offline(aka_wifi_is_up() ? RETRY_MS : OFFLINE_MS);
            continue;
        }
        const uint8_t *ip = (const uint8_t *)&server.ip4;
        ESP_LOGI("lyrion", "connected server=%u.%u.%u.%u:%u", ip[0], ip[1], ip[2], ip[3],
                 server.port);
        lyrion_core_connected(&client->core);
        serve();
        if (!stopping()) {
            ESP_LOGW("lyrion", "server lost");
            lyrion_core_lost(&client->core);
            lyrion_net_disconnect(client->net);
            offline(RETRY_MS);
        }
    }
    lyrion_core_leave(&client->core);
    lyrion_port_stream_close();
    lyrion_net_disconnect(client->net);
    xSemaphoreGive(client->net_done);
    vTaskSuspend(NULL); // deleted by lyrion_task_stop()
}

static void decode_task(void *arg)
{
    (void)arg;
    while (!atomic_load(&client->decode_stopping)) {
        const uint32_t ms = lyrion_decode_step();
        if (ms > 0) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
        }
    }
    xSemaphoreGive(client->decode_done);
    vTaskSuspend(NULL);
}

// ---------------- start and stop ----------------

static void release(void)
{
    if (client == NULL) {
        return;
    }
    if (client->net_task != NULL) {
        vTaskDeleteWithCaps(client->net_task);
    }
    if (client->decode_task != NULL) {
        vTaskDeleteWithCaps(client->decode_task);
    }
    if (client->net_done != NULL) {
        vSemaphoreDelete(client->net_done);
    }
    if (client->decode_done != NULL) {
        vSemaphoreDelete(client->decode_done);
    }
    heap_caps_free(client->ring_memory);
    heap_caps_free(client->chunk);
    heap_caps_free(client->net_memory);
    heap_caps_free(client);
    client = NULL;
}

static bool allocate(void)
{
    client = heap_caps_calloc(1, sizeof(*client), PSRAM);
    if (client == NULL) {
        return false;
    }
    client->ring_memory = heap_caps_malloc(RING_BYTES, PSRAM);
    client->chunk = heap_caps_malloc(LYRION_CHUNK_FRAMES * 2 * sizeof(int32_t), PSRAM);
    client->net_memory = heap_caps_malloc(lyrion_net_bytes(), PSRAM);
    client->net_done = xSemaphoreCreateBinary();
    client->decode_done = xSemaphoreCreateBinary();
    if (keys == NULL) { // kept for good: a late key finds it
        keys = xQueueCreate(KEYS_MAX, sizeof(command_t));
    }
    return client->ring_memory != NULL && client->chunk != NULL && client->net_memory != NULL
           && client->net_done != NULL && client->decode_done != NULL && keys != NULL;
}

static bool start_tasks(void)
{
    if (xTaskCreatePinnedToCoreWithCaps(decode_task, "lyrion_dec", DECODE_STACK_BYTES, NULL,
                                        DECODE_PRIORITY, &client->decode_task, DECODE_CORE,
                                        PSRAM) != pdPASS) {
        return false;
    }
    if (xTaskCreatePinnedToCoreWithCaps(net_task, "lyrion_net", NET_STACK_BYTES, NULL,
                                        NET_PRIORITY, &client->net_task, NET_CORE,
                                        PSRAM) != pdPASS) {
        atomic_store(&client->decode_stopping, true);
        xSemaphoreTake(client->decode_done, portMAX_DELAY);
        return false;
    }
    return true;
}

esp_err_t lyrion_task_start(const char *server, aka_session_t *session)
{
    if (!allocate()) {
        release();
        return ESP_ERR_NO_MEM;
    }
    snprintf(client->server, sizeof(client->server), "%s", server);
    client->session = session;
    uint8_t mac[LYRION_MAC_BYTES] = {0};
    const esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (err != ESP_OK) {
        release();
        return err;
    }
    lyrion_ring_init(&client->ring, client->ring_memory, RING_BYTES);
    client->net = lyrion_net_init(client->net_memory, &client->ring);
    lyrion_decode_init(&client->ring, client->chunk);
    lyrion_core_init(&client->core, mac);
    xQueueReset(keys);
    if (!start_tasks()) {
        release();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void lyrion_task_stop(void)
{
    if (client == NULL) {
        return;
    }
    atomic_store(&client->stopping, true);
    xSemaphoreTake(client->net_done, portMAX_DELAY);
    atomic_store(&client->decode_stopping, true);
    wake_decoder();
    xSemaphoreTake(client->decode_done, portMAX_DELAY);
    release();
}

// At power off the settings are saved next: not with what a server raised.
static esp_err_t shut_down(void)
{
    if (client != NULL) {
        const int back = lyrion_volume_leave(client->core.volume, aka_dsp_volume());
        if (back != LYRION_VOLUME_NONE) {
            return aka_dsp_set_volume(back);
        }
    }
    return ESP_OK;
}

// Equal priorities run in the order of their names: this one before the settings.
AKA_SHUTDOWN(aka_lyrion, shut_down, SHUTDOWN_PRIORITY);

static void post(int key, int value)
{
    const command_t command = {.key = key, .value = value};
    if (keys != NULL && client != NULL && xQueueSend(keys, &command, 0) != pdTRUE) {
        ESP_LOGW("lyrion", "key dropped");
    }
}

void lyrion_task_key(lyrion_key_t key, int value)
{
    post(key, value);
}

void lyrion_task_yield(void)
{
    post(KEY_YIELD, 0);
}
