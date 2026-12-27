// The NimBLE stack: start and stop, advertising, pairing and connections. All
// of it is released on stop. Callbacks and timers run in the host task.
#include <stdatomic.h>
#include <string.h>

#include "aka_ble_adv.h"
#include "aka_ble_policy.h"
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
static struct ble_npl_event list_changed;
static uint8_t own_address_type;
static uint16_t connection = AKA_BLE_NO_CONNECTION;
static bool pairing; // a passkey is on the screen
// The device on a connection that passed aka_ble_policy_link().
static bool trusted;
static aka_ble_addr_t trusted_peer;
// The keys of a device that is pairing again, until the new pairing has proved
// itself: anyone can claim its address.
static struct {
    bool held;
    bool has_ours;
    bool has_theirs;
    ble_addr_t addr;
    struct ble_store_value_sec ours;
    struct ble_store_value_sec theirs;
} set_aside;

static ble_store_write_fn *store_write; // NimBLE's, behind write_record()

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

static int delete_keys(const aka_ble_addr_t *addr)
{
    if (aka_ble_addr_is_nobody(addr)) {
        return BLE_HS_EINVAL;
    }
    const ble_addr_t peer = to_nimble(addr);
    const int rc = ble_store_util_delete_peer(&peer);
    if (rc != 0) {
        ESP_LOGW(TAG, "keys not deleted rc=%d", rc);
    }
    return rc;
}

// ---------------- the keys of a device that pairs again ----------------

static void set_keys_aside(const ble_addr_t *addr)
{
    const struct ble_store_key_sec key = {.peer_addr = *addr};
    set_aside.addr = *addr;
    set_aside.has_ours = ble_store_read_our_sec(&key, &set_aside.ours) == 0;
    set_aside.has_theirs = ble_store_read_peer_sec(&key, &set_aside.theirs) == 0;
    set_aside.held = true;
}

// The new pairing failed: the old keys come back, in place of any it left.
static void restore_keys(void)
{
    if (!set_aside.held) {
        return;
    }
    set_aside.held = false;
    const aka_ble_addr_t peer = from_nimble(&set_aside.addr);
    const aka_ble_bonds_t list = aka_ble_store_bonds();
    (void)delete_keys(&peer);
    if (aka_ble_bonds_find(&list, &peer) < 0) {
        return; // forgotten meanwhile
    }
    int rc = set_aside.has_ours ? ble_store_write_our_sec(&set_aside.ours) : 0;
    if (rc == 0 && set_aside.has_theirs) {
        rc = ble_store_write_peer_sec(&set_aside.theirs);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "keys not restored rc=%d", rc);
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
    restore_keys();
}

static void give_up_pairing(void)
{
    pairing_failed();
    terminate(connection);
}

// Armed when a device connects and again when the passkey appears, so that a
// device that does not pair cannot hold the only connection.
static void on_deadline(struct ble_npl_event *event)
{
    (void)event;
    if (connection != AKA_BLE_NO_CONNECTION && !trusted) {
        give_up_pairing();
    }
}

static void arm_deadline(void)
{
    ble_npl_callout_reset(&pairing_timer, ble_npl_time_ms_to_ticks32(PAIRING_TIMEOUT_MS));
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
    arm_deadline();
}

// The ninth bond takes the place of the oldest.
static void remember(const aka_ble_addr_t *addr)
{
    aka_ble_addr_t evicted;
    bool did_evict = false;
    aka_ble_store_paired(addr, &evicted, &did_evict);
    if (did_evict) {
        (void)delete_keys(&evicted);
    }
    aka_ble_post(AKA_BLE_EVENT_BONDS, NULL, 0);
}

static void on_encrypted(uint16_t handle, int status)
{
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(handle, &desc) != 0) {
        pairing_failed();
        terminate(handle);
        return;
    }
    const aka_ble_addr_t peer = from_nimble(&desc.peer_id_addr);
    const aka_ble_link_t link = {.succeeded = status == 0,
                                 .encrypted = desc.sec_state.encrypted,
                                 .authenticated = desc.sec_state.authenticated,
                                 .pairing = pairing};
    const aka_ble_bonds_t bonds = aka_ble_store_bonds();
    const aka_ble_verdict_t verdict = aka_ble_policy_link(&bonds, &peer, &link);
    char text[AKA_BLE_ADDR_TEXT_BYTES];
    aka_ble_addr_format(&peer, text);
    trusted = verdict == AKA_BLE_LINK_PAIRED || verdict == AKA_BLE_LINK_SECURED;
    trusted_peer = peer;
    if (verdict == AKA_BLE_LINK_REFUSED) {
        pairing_failed();
        terminate(handle);
        return;
    }
    if (verdict == AKA_BLE_LINK_UNLISTED) {
        ESP_LOGW(TAG, "%s is not paired", text);
        (void)delete_keys(&peer);
        terminate(handle);
        return;
    }
    set_aside.held = false; // the new keys have taken over
    if (verdict == AKA_BLE_LINK_PAIRED) {
        ESP_LOGI(TAG, "paired %s", text);
        if (desc.sec_state.bonded) {
            remember(&peer);
        }
        pairing_over(true);
    } else {
        ESP_LOGI(TAG, "secured %s", text);
        ble_npl_callout_stop(&pairing_timer);
    }
    if (desc.sec_state.bonded) {
        aka_ble_store_set_last(&peer);
    }
}

// The device lost its bond and pairs again. The pairing only goes on once the
// old keys are gone; they return if it fails.
static int on_repeat_pairing(uint16_t handle)
{
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(handle, &desc) != 0) {
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }
    restore_keys(); // of an earlier attempt on this connection
    set_keys_aside(&desc.peer_id_addr);
    const aka_ble_addr_t peer = from_nimble(&desc.peer_id_addr);
    // RETRY with the keys still there would ask again for ever.
    if (delete_keys(&peer) != 0) {
        restore_keys();
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }
    return BLE_GAP_REPEAT_PAIRING_RETRY;
}

static aka_ble_record_t record_of(int obj_type)
{
    switch (obj_type) {
    case BLE_STORE_OBJ_TYPE_OUR_SEC:
    case BLE_STORE_OBJ_TYPE_PEER_SEC:
        return AKA_BLE_RECORD_KEY;
    case BLE_STORE_OBJ_TYPE_CCCD:
    case BLE_STORE_OBJ_TYPE_CSFC:
        return AKA_BLE_RECORD_PEER_DATA;
    case BLE_STORE_OBJ_TYPE_PEER_ADDR:
        return AKA_BLE_RECORD_ADDRESS;
    default:
        return AKA_BLE_RECORD_OWN;
    }
}

// The device a record is about; all zero if it is about none.
static aka_ble_addr_t peer_of(int obj_type, const union ble_store_value *value)
{
    switch (obj_type) {
    case BLE_STORE_OBJ_TYPE_OUR_SEC:
    case BLE_STORE_OBJ_TYPE_PEER_SEC:
        return from_nimble(&value->sec.peer_addr);
    case BLE_STORE_OBJ_TYPE_CCCD:
        return from_nimble(&value->cccd.peer_addr);
    case BLE_STORE_OBJ_TYPE_CSFC:
        return from_nimble(&value->csfc.peer_addr);
    default:
        return (aka_ble_addr_t){0};
    }
}

// NimBLE stores records before it says how a pairing went, also for one without
// a passkey, which anyone can do. aka_ble_policy_store() keeps those out. The
// records about a device (not the keys) are written after on_encrypted().
static int write_record(int obj_type, const union ble_store_value *value)
{
    const aka_ble_record_t record = record_of(obj_type);
    const aka_ble_addr_t peer = peer_of(obj_type, value);
    const bool authenticated = record == AKA_BLE_RECORD_KEY && value->sec.authenticated;
    const bool wanted = aka_ble_policy_store(record, &peer, authenticated,
                                             trusted ? &trusted_peer : NULL);
    return wanted ? store_write(obj_type, value) : 0;
}

// NimBLE's store is full. Only for keys is room made: the oldest of our list
// goes. Any other record is left out, because NimBLE's own way of making room
// unpairs a device.
static int on_store_status(struct ble_store_status_event *event, void *arg)
{
    (void)arg;
    if (event->event_code != BLE_STORE_EVENT_OVERFLOW) {
        return 0; // nearly full: go on
    }
    const aka_ble_bonds_t bonds = aka_ble_store_bonds();
    aka_ble_addr_t oldest;
    if (!aka_ble_policy_evict(record_of(event->overflow.obj_type), &bonds, &oldest)) {
        return BLE_HS_ESTORE_CAP;
    }
    char text[AKA_BLE_ADDR_TEXT_BYTES];
    aka_ble_addr_format(&oldest, text);
    ESP_LOGI(TAG, "bond list full, forgetting the oldest %s", text);
    const int rc = delete_keys(&oldest);
    (void)aka_ble_store_remove(&oldest);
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
    trusted = false;
    aka_ble_gatt_connected(handle);
    ESP_LOGI(TAG, "connected");
    aka_ble_set_state(AKA_BLE_CONNECTED);
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(handle, &desc) == 0) {
        const aka_ble_addr_t peer = from_nimble(&desc.peer_id_addr);
        if (aka_ble_addr_is_nobody(&peer)) {
            ESP_LOGW(TAG, "device without an address");
            terminate(handle);
            return;
        }
    }
    arm_deadline();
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
    restore_keys();
    ble_npl_callout_stop(&pairing_timer);
    connection = AKA_BLE_NO_CONNECTION;
    trusted = false;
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
    aka_ble_addr_t keys[AKA_BLE_BONDS_MAX];
    for (int i = 0; i < count; i++) {
        keys[i] = from_nimble(&peers[i]);
        if (aka_ble_bonds_find(&list, &keys[i]) < 0) {
            (void)delete_keys(&keys[i]);
        }
    }
    const aka_ble_bonds_t kept = aka_ble_policy_with_keys(&list, keys, count);
    for (int i = 0; i < list.count; i++) {
        if (aka_ble_bonds_find(&kept, &list.addr[i]) < 0) {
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
    if (pairing) {
        give_up_pairing();
    }
}

// Devices were forgotten: their keys go and a connection with one ends. Here in
// the host task, not with ble_gap_unpair(), which refuses while advertising.
static void on_list_changed(struct ble_npl_event *event)
{
    (void)event;
    const aka_ble_bonds_t list = aka_ble_store_bonds();
    ble_addr_t peers[AKA_BLE_BONDS_MAX];
    int count = 0;
    const int rc = ble_store_util_bonded_peers(peers, &count, AKA_BLE_BONDS_MAX);
    if (rc != 0) {
        ESP_LOGE(TAG, "bonded peers rc=%d", rc);
        count = 0; // the connection is still ended below
    }
    for (int i = 0; i < count; i++) {
        const aka_ble_addr_t peer = from_nimble(&peers[i]);
        if (aka_ble_bonds_find(&list, &peer) < 0) {
            (void)delete_keys(&peer);
        }
    }
    // A connection that is not trusted yet meets the list in on_encrypted().
    if (trusted && aka_ble_bonds_find(&list, &trusted_peer) < 0) {
        trusted = false;
        terminate(connection);
    }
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
    ble_npl_event_deinit(&list_changed);
    const esp_err_t err = nimble_port_deinit();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stack deinit rc=%s", esp_err_to_name(err));
    }
    connection = AKA_BLE_NO_CONNECTION;
    pairing = false;
    trusted = false;
    set_aside.held = false;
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
    ble_npl_callout_init(&pairing_timer, nimble_port_get_dflt_eventq(), on_deadline, NULL);
    ble_npl_event_init(&reject_requested, on_reject, NULL);
    ble_npl_event_init(&list_changed, on_list_changed, NULL);
    aka_ble_gatt_started();
    configure();
    const int rc = aka_ble_gatt_register();
    ble_store_config_init();
    store_write = ble_hs_cfg.store_write_cb;
    ble_hs_cfg.store_write_cb = write_record;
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

bool aka_ble_stack_allows(uint16_t handle)
{
    return handle == connection && (trusted || pairing);
}

void aka_ble_stack_list_changed(void)
{
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &list_changed);
}

void aka_ble_stack_reject(void)
{
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &reject_requested);
}
