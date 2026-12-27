// The NimBLE stack: start and stop, advertising, pairing and connections. All
// of it is released on stop. Callbacks and timers run in the host task.
#include <stdatomic.h>
#include <string.h>

#include "aka_ble_adv.h"
#include "aka_ble_priv.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "sdkconfig.h"
#include "services/gap/ble_svc_gap.h"

// The host task writes NVS (the bonds) from a stack in PSRAM, which is safe
// only while a flash write leaves the cache on.
#if !CONFIG_SPIRAM_XIP_FROM_PSRAM
#error "the NimBLE host stack in PSRAM needs CONFIG_SPIRAM_XIP_FROM_PSRAM"
#endif

#define HOST_STACK_BYTES 8192 // in PSRAM; holds the pairing's key exchange
#define HOST_PRIORITY (configMAX_PRIORITIES - 4)
#define HOST_CORE 0
#define SYNC_TIMEOUT_MS 5000
#define EXIT_TIMEOUT_MS 5000
#define PAIRING_TIMEOUT_MS 30000
#define PASSKEY_LIMIT 1000000

static const char *TAG = AKA_BLE_TAG;

void ble_store_config_init(void); // NimBLE has no header for it

// The first three are made once and kept.
static SemaphoreHandle_t synced;
static SemaphoreHandle_t exited;
static TaskHandle_t host_task;
static atomic_bool stopping;

// Host task only, except where noted.
static struct ble_npl_callout pairing_timer;
static struct ble_npl_event reject_requested;
static uint8_t own_address_type;
static uint16_t connection = AKA_BLE_NO_CONNECTION;
static bool pairing; // a passkey is on the screen

static int on_gap(struct ble_gap_event *event, void *arg);

static aka_ble_addr_t from_nimble(const ble_addr_t *addr)
{
    aka_ble_addr_t out = {.type = (uint8_t)(addr->type & 1)};
    memcpy(out.val, addr->val, sizeof(out.val));
    return out;
}

static ble_addr_t to_nimble(const aka_ble_addr_t *addr)
{
    ble_addr_t out = {.type = addr->type != 0 ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC};
    memcpy(out.val, addr->val, sizeof(out.val));
    return out;
}

static void delete_keys(const aka_ble_addr_t *addr)
{
    const ble_addr_t peer = to_nimble(addr);
    const int rc = ble_store_util_delete_peer(&peer);
    if (rc != 0) {
        ESP_LOGW(TAG, "keys not deleted rc=%d", rc);
    }
}

// ---------------- advertising ----------------

// The name in the advertisement, the update service in the scan response.
static int set_fields(void)
{
    struct ble_hs_adv_fields fields = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .name = (const uint8_t *)AKA_BLE_DEVICE_NAME,
        .name_len = sizeof(AKA_BLE_DEVICE_NAME) - 1,
        .name_is_complete = 1,
    };
    struct ble_hs_adv_fields response = {
        .uuids128 = aka_ble_gatt_service_uuid(),
        .num_uuids128 = 1,
        .uuids128_is_complete = 1,
    };
    const int rc = ble_gap_adv_set_fields(&fields);
    return rc != 0 ? rc : ble_gap_adv_rsp_set_fields(&response);
}

static int start_advertising(const aka_ble_adv_t *step)
{
    const struct ble_gap_adv_params params = {
        .conn_mode = step->directed ? BLE_GAP_CONN_MODE_DIR : BLE_GAP_CONN_MODE_UND,
        .disc_mode = step->directed ? BLE_GAP_DISC_MODE_NON : BLE_GAP_DISC_MODE_GEN,
        .high_duty_cycle = 0, // high duty would end after 1.28 s
    };
    const ble_addr_t peer = to_nimble(&step->peer);
    const int rc = set_fields();
    return rc != 0 ? rc
                   : ble_gap_adv_start(own_address_type, step->directed ? &peer : NULL,
                                       step->duration_ms != 0 ? step->duration_ms : BLE_HS_FOREVER,
                                       &params, on_gap, NULL);
}

static void advertise(aka_ble_adv_t step)
{
    if (atomic_load(&stopping) || connection != AKA_BLE_NO_CONNECTION) {
        return;
    }
    int rc = start_advertising(&step);
    if (rc != 0 && step.directed) {
        ESP_LOGW(TAG, "directed advertising rc=%d", rc);
        step = aka_ble_adv_next();
        rc = start_advertising(&step);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "advertising rc=%d", rc);
        return;
    }
    ESP_LOGI(TAG, "advertising name=%s", AKA_BLE_DEVICE_NAME);
    if (step.directed) {
        char text[AKA_BLE_ADDR_TEXT_BYTES];
        aka_ble_addr_format(&step.peer, text);
        ESP_LOGI(TAG, "directed at %s for %d s", text, step.duration_ms / 1000);
    }
    aka_ble_set_state(AKA_BLE_VISIBLE);
}

static void advertise_from_the_start(void)
{
    const aka_ble_bonds_t bonds = aka_ble_store_bonds();
    aka_ble_addr_t last;
    const bool known = aka_ble_store_last(&last);
    advertise(aka_ble_adv_first(&bonds, known ? &last : NULL));
}

// ---------------- pairing ----------------

static void pairing_over(bool paired)
{
    ble_npl_callout_stop(&pairing_timer);
    pairing = false;
    aka_ble_set_passkey(AKA_BLE_NO_PASSKEY);
    const aka_ble_event_pairing_t event = {.paired = paired};
    aka_ble_post(AKA_BLE_EVENT_PAIRING_ENDED, &event, sizeof(event));
}

static void terminate(uint16_t handle)
{
    const int rc = ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
    if (rc != 0 && rc != BLE_HS_ENOTCONN && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "disconnect rc=%d", rc);
    }
}

static void pairing_failed(void)
{
    ESP_LOGW(TAG, "pairing failed");
    pairing_over(false);
}

static void give_up_pairing(struct ble_npl_event *event)
{
    (void)event;
    if (pairing) {
        pairing_failed();
        terminate(connection);
    }
}

static void show_passkey(uint16_t handle, uint8_t action)
{
    if (action != BLE_SM_IOACT_DISP) {
        pairing_failed();
        terminate(handle);
        return;
    }
    struct ble_sm_io io = {.action = action, .passkey = esp_random() % PASSKEY_LIMIT};
    const int rc = ble_sm_inject_io(handle, &io);
    if (rc != 0) {
        ESP_LOGE(TAG, "passkey rc=%d", rc);
        pairing_failed();
        terminate(handle);
        return;
    }
    pairing = true;
    aka_ble_set_passkey(io.passkey);
    aka_ble_post(AKA_BLE_EVENT_PASSKEY, NULL, 0);
    ble_npl_callout_reset(&pairing_timer, ble_npl_time_ms_to_ticks32(PAIRING_TIMEOUT_MS));
}

// The ninth bond takes the place of the oldest.
static void remember(const aka_ble_addr_t *addr)
{
    aka_ble_addr_t evicted;
    bool did_evict = false;
    aka_ble_store_paired(addr, &evicted, &did_evict);
    if (did_evict) {
        delete_keys(&evicted);
    }
    aka_ble_post(AKA_BLE_EVENT_BONDS, NULL, 0);
}

// A pairing without a passkey still leaves keys behind; they would take the
// place of a real bond.
static void drop_unwanted_keys(const aka_ble_addr_t *peer)
{
    const aka_ble_bonds_t bonds = aka_ble_store_bonds();
    if (aka_ble_bonds_find(&bonds, peer) < 0) {
        delete_keys(peer);
    }
}

static void on_encrypted(uint16_t handle, int status)
{
    struct ble_gap_conn_desc desc;
    const bool found = ble_gap_conn_find(handle, &desc) == 0;
    const aka_ble_addr_t peer = found ? from_nimble(&desc.peer_id_addr) : (aka_ble_addr_t){0};
    if (status != 0 || !found || !desc.sec_state.encrypted || !desc.sec_state.authenticated) {
        pairing_failed();
        if (status == 0 && found && desc.sec_state.bonded) {
            drop_unwanted_keys(&peer);
        }
        terminate(handle);
        return;
    }
    char text[AKA_BLE_ADDR_TEXT_BYTES];
    aka_ble_addr_format(&peer, text);
    if (pairing) {
        ESP_LOGI(TAG, "paired %s", text);
        if (desc.sec_state.bonded) {
            remember(&peer);
        }
        pairing_over(true);
    } else {
        ESP_LOGI(TAG, "secured %s", text);
    }
    if (desc.sec_state.bonded) {
        aka_ble_store_set_last(&peer);
    }
}

// The device lost its bond and pairs again: the old keys go.
static int on_repeat_pairing(uint16_t handle)
{
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(handle, &desc) != 0) {
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }
    const aka_ble_addr_t peer = from_nimble(&desc.peer_id_addr);
    delete_keys(&peer);
    (void)aka_ble_store_remove(&peer); // not in the list is fine
    aka_ble_post(AKA_BLE_EVENT_BONDS, NULL, 0);
    return BLE_GAP_REPEAT_PAIRING_RETRY;
}

// NimBLE's own store of keys is full: the oldest of our list goes.
static int on_store_status(struct ble_store_status_event *event, void *arg)
{
    const bool keys = event->event_code == BLE_STORE_EVENT_OVERFLOW &&
                      (event->overflow.obj_type == BLE_STORE_OBJ_TYPE_OUR_SEC ||
                       event->overflow.obj_type == BLE_STORE_OBJ_TYPE_PEER_SEC);
    const aka_ble_bonds_t bonds = keys ? aka_ble_store_bonds() : (aka_ble_bonds_t){0};
    if (bonds.count == 0) {
        return ble_store_util_status_rr(event, arg);
    }
    char text[AKA_BLE_ADDR_TEXT_BYTES];
    aka_ble_addr_format(&bonds.addr[0], text);
    ESP_LOGI(TAG, "bond list full, forgetting the oldest %s", text);
    const ble_addr_t oldest = to_nimble(&bonds.addr[0]);
    const int rc = ble_store_util_delete_peer(&oldest);
    (void)aka_ble_store_remove(&bonds.addr[0]);
    return rc;
}

// ---------------- the connection ----------------

static void on_connect(uint16_t handle, int status)
{
    if (status != 0) {
        advertise_from_the_start();
        return;
    }
    connection = handle;
    aka_ble_gatt_connected(handle);
    ESP_LOGI(TAG, "connected");
    aka_ble_set_state(AKA_BLE_CONNECTED);
    // A new device is asked to pair at once, a known one to encrypt.
    const int rc = ble_gap_security_initiate(handle);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "security request rc=%d", rc);
    }
}

static void on_disconnect(int reason)
{
    if (pairing) {
        pairing_failed();
    }
    connection = AKA_BLE_NO_CONNECTION;
    aka_ble_gatt_disconnected();
    ESP_LOGI(TAG, "disconnected reason=%d", reason);
    advertise_from_the_start();
}

static int on_gap(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        on_connect(event->connect.conn_handle, event->connect.status);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        on_disconnect(event->disconnect.reason);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (event->adv_complete.reason == BLE_HS_ETIMEOUT) {
            advertise(aka_ble_adv_next());
        }
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        show_passkey(event->passkey.conn_handle, event->passkey.params.action);
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        on_encrypted(event->enc_change.conn_handle, event->enc_change.status);
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        return on_repeat_pairing(event->repeat_pairing.conn_handle);
    default:
        break;
    }
    return 0;
}

// ---------------- the host ----------------

// The keys and the list agree again: forgetting while the stack was off, or a
// factory reset, only touched the list.
static void reconcile(void)
{
    ble_addr_t peers[AKA_BLE_BONDS_MAX];
    int count = 0;
    const int rc = ble_store_util_bonded_peers(peers, &count, AKA_BLE_BONDS_MAX);
    if (rc != 0) {
        ESP_LOGE(TAG, "bonded peers rc=%d", rc);
        return;
    }
    const aka_ble_bonds_t list = aka_ble_store_bonds();
    aka_ble_bonds_t with_keys = {0};
    for (int i = 0; i < count; i++) {
        const aka_ble_addr_t peer = from_nimble(&peers[i]);
        if (aka_ble_bonds_find(&list, &peer) < 0) {
            delete_keys(&peer);
        } else {
            with_keys = aka_ble_bonds_add(with_keys, &peer, NULL, NULL);
        }
    }
    for (int i = 0; i < list.count; i++) {
        if (aka_ble_bonds_find(&with_keys, &list.addr[i]) < 0) {
            (void)aka_ble_store_remove(&list.addr[i]);
        }
    }
}

static void on_sync(void)
{
    uint8_t address[AKA_BLE_ADDR_BYTES];
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &own_address_type);
    }
    if (rc == 0) {
        rc = ble_hs_id_copy_addr(own_address_type, address, NULL);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "no address rc=%d", rc);
        return; // the start times out
    }
    aka_ble_addr_t own = {0};
    memcpy(own.val, address, sizeof(own.val));
    char text[AKA_BLE_ADDR_TEXT_BYTES];
    aka_ble_addr_format(&own, text);
    ESP_LOGI(TAG, "address %s", text);
    reconcile();
    advertise_from_the_start();
    (void)xSemaphoreGive(synced);
}

static void on_reset(int reason)
{
    ESP_LOGE(TAG, "host reset reason=%d", reason);
}

static void on_reject(struct ble_npl_event *event)
{
    (void)event;
    give_up_pairing(NULL);
}

static void run_host(void *arg)
{
    (void)arg;
    nimble_port_run(); // until nimble_port_stop()
    (void)xSemaphoreGive(exited);
    vTaskSuspend(NULL); // aka_ble_stack_stop() deletes it
}

static void configure(void)
{
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = on_store_status;
    // LE Secure Connections only, the passkey shown here and typed there.
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_sc_only = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
}

static bool make_semaphores(void)
{
    if (synced == NULL) {
        synced = xSemaphoreCreateBinary();
    }
    if (exited == NULL) {
        exited = xSemaphoreCreateBinary();
    }
    return synced != NULL && exited != NULL;
}

// The host task has ended or never ran.
static void release(void)
{
    if (host_task != NULL) {
        vTaskDeleteWithCaps(host_task);
        host_task = NULL;
    }
    aka_ble_gatt_stopped();
    ble_npl_callout_stop(&pairing_timer);
    ble_npl_callout_deinit(&pairing_timer);
    ble_npl_event_deinit(&reject_requested);
    const esp_err_t err = nimble_port_deinit();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stack deinit rc=%s", esp_err_to_name(err));
    }
    connection = AKA_BLE_NO_CONNECTION;
    pairing = false;
    aka_ble_set_passkey(AKA_BLE_NO_PASSKEY);
}

void aka_ble_stack_stop(void)
{
    atomic_store(&stopping, true);
    if (host_task != NULL) {
        const int rc = nimble_port_stop();
        if (rc != 0) {
            ESP_LOGE(TAG, "host stop rc=%d", rc);
        } else if (xSemaphoreTake(exited, pdMS_TO_TICKS(EXIT_TIMEOUT_MS)) != pdTRUE) {
            ESP_LOGE(TAG, "host task did not end");
        }
    }
    release();
}

esp_err_t aka_ble_stack_start(void)
{
    if (!make_semaphores()) {
        return ESP_ERR_NO_MEM;
    }
    atomic_store(&stopping, false);
    (void)xSemaphoreTake(synced, 0);
    (void)xSemaphoreTake(exited, 0);
    esp_err_t err = nimble_port_init(); // the controller and the host
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stack init rc=%s", esp_err_to_name(err));
        return err; // nimble_port_init() has released what it took
    }
    ble_npl_callout_init(&pairing_timer, nimble_port_get_dflt_eventq(), give_up_pairing, NULL);
    ble_npl_event_init(&reject_requested, on_reject, NULL);
    aka_ble_gatt_started();
    configure();
    const int rc = aka_ble_gatt_register();
    ble_store_config_init();
    if (rc != 0) {
        ESP_LOGE(TAG, "services rc=%d", rc);
        release();
        return ESP_FAIL;
    }
    if (xTaskCreatePinnedToCoreWithCaps(run_host, "nimble_host", HOST_STACK_BYTES, NULL,
                                        HOST_PRIORITY, &host_task, HOST_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        host_task = NULL;
        release();
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(synced, pdMS_TO_TICKS(SYNC_TIMEOUT_MS)) != pdTRUE) {
        ESP_LOGE(TAG, "the controller did not answer");
        aka_ble_stack_stop();
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

void aka_ble_stack_unpair(const aka_ble_addr_t *addr)
{
    const ble_addr_t peer = to_nimble(addr);
    const int rc = ble_gap_unpair(&peer); // ends its connection too
    if (rc != 0 && rc != BLE_HS_ENOENT) {
        ESP_LOGW(TAG, "unpair rc=%d", rc);
    }
}

void aka_ble_stack_reject(void)
{
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &reject_requested);
}
