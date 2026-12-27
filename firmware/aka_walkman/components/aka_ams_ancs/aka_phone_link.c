// The link to the iPhone, in the NimBLE host task. It only listens to what
// aka_ble's connection does: advertising, pairing and who may connect stay
// aka_ble's business. aka_ble has no call for "the host task runs", so the
// linker sends nimble_port_run() through here (CMakeLists.txt).
#include <string.h>

#include "aka_ble.h"
#include "aka_phone_gate.h"
#include "aka_phone_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"

#define NO_CONNECTION 0xFFFF
#define SETTLE_MS 1000     // after encryption, so that aka_ble has saved the bond
#define RETRY_MS 5000      // the iPhone may first ask its user
#define RETRIES_MAX 6
#define TICK_MS 500        // the position on the screen
#define ANSWER_MS 5000     // for a request to the ANCS

static const char *TAG = "ams";

static const uint8_t NOTIFY_OFF[] = {0, 0};
static const uint8_t INDICATE_ON[] = {2, 0};

// The host task only.
static aka_phone_t *phone; // NULL while AMS and ANCS are off
static uint16_t connection = NO_CONNECTION;
static uint16_t known = NO_CONNECTION; // the connection that passed trusted()
static int retries;
static struct ble_gap_event_listener listener;
static struct ble_npl_callout start_timer, tick_timer, answer_timer;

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

// Back to what it is without an iPhone.
static void forget_phone(void)
{
    ble_npl_callout_stop(&start_timer);
    ble_npl_callout_stop(&tick_timer);
    ble_npl_callout_stop(&answer_timer);
    known = NO_CONNECTION;
    aka_phone_gate_ready(false, 0);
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
        aka_phone_gate_ready(false, 0);
        phone->notify.count = 0;
        phone->notify.asking = AKA_PHONE_ASK_NOTHING;
        known = connection;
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
    aka_phone_gate_ready(phone->gatt.chr[AKA_PHONE_AMS_COMMAND].value != 0, phone->offered);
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

static void on_notification(uint16_t from, uint16_t handle, struct os_mbuf *om)
{
    uint16_t length = 0;
    // Any device that is connected can send one, paired or not, and for handle
    // 0 too, which is what a characteristic that was not found reads as here.
    if (phone == NULL || handle == 0 || known == NO_CONNECTION || from != known ||
        ble_hs_mbuf_to_flat(om, phone->packet, sizeof(phone->packet), &length) != 0) {
        return;
    }
    const uint8_t *data = phone->packet;
    if (handle == phone->gatt.chr[AKA_PHONE_SERVICE_CHANGED].value) {
        forget_phone();
        retries = 0;
        arm(&start_timer, SETTLE_MS);
        return;
    }
    const uint32_t before = phone->offered;
    aka_phone_ams_notified(phone, handle, data, length);
    if (phone->offered != before) {
        aka_phone_gate_ready(true, phone->offered);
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
        on_notification(event->notify_rx.conn_handle, event->notify_rx.attr_handle,
                        event->notify_rx.om);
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

static void send_command(uint8_t command)
{
    if (phone != NULL &&
        !aka_phone_gatt_write(phone->gatt.chr[AKA_PHONE_AMS_COMMAND].value,
                              AKA_PHONE_WRITE_COMMAND, &command, 1)) {
        ESP_LOGW(TAG, "command=%u dropped", (unsigned)command);
    }
}

// ---------------- the host task ----------------

static void host_started(void)
{
    struct ble_npl_eventq *queue = nimble_port_get_dflt_eventq();
    ble_npl_callout_init(&start_timer, queue, on_start_time, NULL);
    ble_npl_callout_init(&tick_timer, queue, on_tick, NULL);
    ble_npl_callout_init(&answer_timer, queue, on_answer_time, NULL);
    connection = NO_CONNECTION;
    const int rc = ble_gap_event_listener_register(&listener, on_gap, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "listener rc=%d", rc);
    }
    aka_phone_gate_open(reconcile, send_command);
    reconcile();
}

static void host_stopping(void)
{
    aka_phone_gate_close();
    connection = NO_CONNECTION;
    if (phone != NULL) {
        turn_off();
    }
    (void)ble_gap_event_listener_unregister(&listener);
    ble_npl_callout_deinit(&start_timer);
    ble_npl_callout_deinit(&tick_timer);
    ble_npl_callout_deinit(&answer_timer);
}

void __real_nimble_port_run(void);
void __wrap_nimble_port_run(void);

void __wrap_nimble_port_run(void)
{
    host_started();
    __real_nimble_port_run(); // until Bluetooth is turned off
    host_stopping();
}
