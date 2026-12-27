// The link to the iPhone, in the NimBLE host task. It only listens to what
// aka_ble's connection does: advertising, pairing and who may connect stay
// aka_ble's business. aka_ble has no call for "the host task runs", so the
// linker sends nimble_port_run() through here (CMakeLists.txt).
#include <string.h>

#include "aka_ble.h"
#include "aka_phone_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"

#define NO_CONNECTION 0xFFFF
#define SETTLE_MS 1000     // after encryption, so that aka_ble has saved the bond
#define RETRY_MS 5000      // the iPhone may first ask its user
#define RETRIES_MAX 6
#define TICK_MS 500        // the position on the screen
#define ANSWER_MS 5000     // for a request to the ANCS
#define APPLY_WAIT_MS 1000
#define COMMANDS_MAX 16
#define PACKET_BYTES 256   // the preferred MTU of aka_ble

static const char *TAG = "ams";

static const uint8_t NOTIFY_OFF[] = {0, 0};
static const uint8_t INDICATE_ON[] = {2, 0};

// Behind `gate`: what other tasks may touch.
static SemaphoreHandle_t gate;
static StaticSemaphore_t gate_memory, applied_memory;
static SemaphoreHandle_t applied;
static bool running; // the host task takes events
static bool ready;   // the remote command characteristic is there
static uint32_t offered;
static uint8_t commands[COMMANDS_MAX];
static int command_count;

// The host task only.
static aka_phone_t *phone; // NULL while AMS and ANCS are off
static uint16_t connection = NO_CONNECTION;
static int retries;
static struct ble_gap_event_listener listener;
static struct ble_npl_event apply_event, command_event;
static struct ble_npl_callout start_timer, tick_timer, answer_timer;

__attribute__((constructor)) static void create_locks(void)
{
    gate = xSemaphoreCreateMutexStatic(&gate_memory);
    applied = xSemaphoreCreateBinaryStatic(&applied_memory);
}

aka_phone_gatt_t *aka_phone_gatt_state(void)
{
    return phone != NULL ? &phone->gatt : NULL;
}

uint16_t aka_phone_connection(void)
{
    return connection;
}

static void arm(struct ble_npl_callout *timer, unsigned ms)
{
    ble_npl_callout_reset(timer, ble_npl_time_ms_to_ticks32(ms));
}

static void set_ready(bool now_ready, uint32_t now_offered)
{
    (void)xSemaphoreTake(gate, portMAX_DELAY);
    ready = now_ready;
    offered = now_offered;
    command_count = 0;
    (void)xSemaphoreGive(gate);
}

// Back to what it is without an iPhone.
static void forget_phone(void)
{
    ble_npl_callout_stop(&start_timer);
    ble_npl_callout_stop(&tick_timer);
    ble_npl_callout_stop(&answer_timer);
    set_ready(false, 0);
    if (phone == NULL) {
        return;
    }
    aka_phone_gatt_reset(&phone->gatt);
    phone->ams = (aka_ams_state_t){0};
    phone->offered = 0;
    phone->notify.count = 0;
    phone->notify.asking = AKA_PHONE_ASK_NOTHING;
    aka_phone_ams_publish(phone);
}

// Only an encrypted link to a paired device, with the passkey typed.
static bool trusted(void)
{
    struct ble_gap_conn_desc desc;
    if (connection == NO_CONNECTION || ble_gap_conn_find(connection, &desc) != 0 ||
        !desc.sec_state.encrypted || !desc.sec_state.authenticated) {
        return false;
    }
    aka_ble_addr_t bonds[AKA_BLE_BONDS_MAX];
    const int count = aka_ble_bonds(bonds, AKA_BLE_BONDS_MAX);
    for (int i = 0; i < count; i++) {
        if (memcmp(bonds[i].val, desc.peer_id_addr.val, sizeof(bonds[i].val)) == 0) {
            return true;
        }
    }
    return false;
}

static void on_start_time(struct ble_npl_event *event)
{
    (void)event;
    if (phone != NULL && trusted()) {
        set_ready(false, 0);
        phone->notify.count = 0;
        phone->notify.asking = AKA_PHONE_ASK_NOTHING;
        aka_phone_gatt_discover(&phone->gatt, connection);
    }
}

void aka_phone_discovered(void)
{
    const aka_phone_chr_t *changed = &phone->gatt.chr[AKA_PHONE_SERVICE_CHANGED];
    if (changed->config != 0) {
        // The iPhone adds and removes its services; it says so here.
        (void)aka_phone_gatt_write(changed->config, AKA_PHONE_WRITE_SUBSCRIBE, INDICATE_ON,
                                   sizeof(INDICATE_ON));
    }
    aka_phone_ams_start(phone);
    aka_phone_ancs_start(phone);
    set_ready(phone->gatt.chr[AKA_PHONE_AMS_COMMAND].value != 0, phone->offered);
    arm(&tick_timer, TICK_MS);
}

void aka_phone_written(aka_phone_write_tag_t tag, int status)
{
    if (status == 0 || phone == NULL) {
        return;
    }
    ESP_LOGW(TAG, "write tag=%d rc=%d", (int)tag, status);
    if (tag == AKA_PHONE_WRITE_REQUEST) {
        aka_phone_ancs_failed(phone);
    } else if (tag != AKA_PHONE_WRITE_COMMAND && connection != NO_CONNECTION &&
               retries < RETRIES_MAX && !ble_npl_callout_is_active(&start_timer)) {
        retries++;
        arm(&start_timer, RETRY_MS);
    }
}

static void on_tick(struct ble_npl_event *event)
{
    (void)event;
    if (phone == NULL || connection == NO_CONNECTION) {
        return;
    }
    if (phone->ams.playback != AKA_AMS_PAUSED) {
        aka_phone_ams_publish(phone);
    }
    arm(&tick_timer, TICK_MS);
}

static void on_answer_time(struct ble_npl_event *event)
{
    (void)event;
    if (phone != NULL) {
        aka_phone_ancs_failed(phone);
    }
}

void aka_phone_link_deadline(bool waiting)
{
    if (waiting) {
        arm(&answer_timer, ANSWER_MS);
    } else {
        ble_npl_callout_stop(&answer_timer);
    }
}

static void on_notification(uint16_t handle, struct os_mbuf *om)
{
    static uint8_t data[PACKET_BYTES]; // the host task's only
    uint16_t length = 0;
    if (phone == NULL || ble_hs_mbuf_to_flat(om, data, sizeof(data), &length) != 0) {
        return;
    }
    if (handle == phone->gatt.chr[AKA_PHONE_SERVICE_CHANGED].value) {
        forget_phone();
        retries = 0;
        arm(&start_timer, SETTLE_MS);
        return;
    }
    const uint32_t before = phone->offered;
    aka_phone_ams_notified(phone, handle, data, length);
    if (phone->offered != before) {
        set_ready(true, phone->offered);
    }
    aka_phone_ancs_notified(phone, handle, data, length);
}

static int on_gap(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            connection = event->connect.conn_handle;
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        connection = NO_CONNECTION;
        forget_phone();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (event->enc_change.status == 0) {
            retries = 0;
            arm(&start_timer, SETTLE_MS);
        }
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        on_notification(event->notify_rx.attr_handle, event->notify_rx.om);
        break;
    default:
        break;
    }
    return 0;
}

// ---------------- on and off ----------------

static void turn_on(void)
{
    phone = heap_caps_calloc(1, sizeof(*phone), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (phone == NULL) {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    aka_phone_gatt_reset(&phone->gatt);
    ESP_LOGI(TAG, "on bytes=%u", (unsigned)sizeof(*phone));
    retries = 0;
    arm(&start_timer, SETTLE_MS); // does nothing without a paired device
}

// Tells the iPhone to stop sending; no answer is waited for.
static void unsubscribe(void)
{
    for (int i = 0; connection != NO_CONNECTION && i < AKA_PHONE_CHR_COUNT; i++) {
        const uint16_t config = phone->gatt.chr[i].config;
        if (config != 0) {
            (void)ble_gattc_write_flat(connection, config, NOTIFY_OFF, sizeof(NOTIFY_OFF), NULL,
                                       NULL);
        }
    }
}

static void turn_off(void)
{
    unsubscribe();
    forget_phone();
    heap_caps_free(phone);
    phone = NULL;
    ESP_LOGI(TAG, "off");
}

static void reconcile(void)
{
    const bool wanted = aka_phone_enabled();
    if (wanted && phone == NULL) {
        turn_on();
    } else if (!wanted && phone != NULL) {
        turn_off();
    }
}

static void on_apply(struct ble_npl_event *event)
{
    (void)event;
    reconcile();
    (void)xSemaphoreGive(applied);
}

static void on_command(struct ble_npl_event *event)
{
    (void)event;
    uint8_t wanted[COMMANDS_MAX];
    (void)xSemaphoreTake(gate, portMAX_DELAY);
    const int count = command_count;
    memcpy(wanted, commands, (size_t)count);
    command_count = 0;
    (void)xSemaphoreGive(gate);
    for (int i = 0; phone != NULL && i < count; i++) {
        if (!aka_phone_gatt_write(phone->gatt.chr[AKA_PHONE_AMS_COMMAND].value,
                                  AKA_PHONE_WRITE_COMMAND, &wanted[i], 1)) {
            ESP_LOGW(TAG, "command=%u dropped", (unsigned)wanted[i]);
        }
    }
}

// ---------------- the host task ----------------

static void host_started(void)
{
    struct ble_npl_eventq *queue = nimble_port_get_dflt_eventq();
    ble_npl_event_init(&apply_event, on_apply, NULL);
    ble_npl_event_init(&command_event, on_command, NULL);
    ble_npl_callout_init(&start_timer, queue, on_start_time, NULL);
    ble_npl_callout_init(&tick_timer, queue, on_tick, NULL);
    ble_npl_callout_init(&answer_timer, queue, on_answer_time, NULL);
    connection = NO_CONNECTION;
    const int rc = ble_gap_event_listener_register(&listener, on_gap, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "listener rc=%d", rc);
    }
    (void)xSemaphoreTake(gate, portMAX_DELAY);
    running = true;
    (void)xSemaphoreGive(gate);
    reconcile();
}

static void host_stopping(void)
{
    (void)xSemaphoreTake(gate, portMAX_DELAY);
    running = false;
    (void)xSemaphoreGive(gate);
    connection = NO_CONNECTION;
    if (phone != NULL) {
        turn_off();
    }
    (void)ble_gap_event_listener_unregister(&listener);
    ble_npl_callout_deinit(&start_timer);
    ble_npl_callout_deinit(&tick_timer);
    ble_npl_callout_deinit(&answer_timer);
    ble_npl_event_deinit(&apply_event);
    ble_npl_event_deinit(&command_event);
}

void __real_nimble_port_run(void);
void __wrap_nimble_port_run(void);

void __wrap_nimble_port_run(void)
{
    host_started();
    __real_nimble_port_run(); // until Bluetooth is turned off
    host_stopping();
}

// ---------------- from other tasks ----------------

esp_err_t aka_phone_link_init(void)
{
    return gate != NULL && applied != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

void aka_phone_link_apply(bool wait)
{
    (void)xSemaphoreTake(gate, portMAX_DELAY);
    const bool posted = running; // else the host task looks when it starts
    if (posted) {
        (void)xSemaphoreTake(applied, 0);
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &apply_event);
    }
    (void)xSemaphoreGive(gate);
    if (posted && wait && xSemaphoreTake(applied, pdMS_TO_TICKS(APPLY_WAIT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "the switch takes longer");
    }
}

static bool needs_offer(aka_ams_command_t command)
{
    return command == AKA_AMS_CMD_LIKE || command == AKA_AMS_CMD_DISLIKE;
}

esp_err_t aka_phone_link_command(aka_ams_command_t command, int times)
{
    esp_err_t err = ESP_OK;
    (void)xSemaphoreTake(gate, portMAX_DELAY);
    if (!running || !ready) {
        err = ESP_ERR_INVALID_STATE; // no iPhone
    } else if (needs_offer(command) && (offered & (1u << command)) == 0) {
        err = ESP_ERR_NOT_SUPPORTED;
    } else {
        for (int i = 0; i < times && command_count < COMMANDS_MAX; i++) {
            commands[command_count++] = (uint8_t)command;
        }
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &command_event);
    }
    (void)xSemaphoreGive(gate);
    return err;
}
