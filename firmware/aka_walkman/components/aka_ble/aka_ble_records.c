#include <string.h>

#include "aka_ble_policy.h"
#include "aka_ble_priv.h"
#include "aka_ble_records.h"
#include "esp_log.h"
#include "host/ble_store.h"
#include "nvs.h"

#define NVS_SPACE "aka_ble"
#define ASIDE_KEY "aside"

static const char *TAG = AKA_BLE_TAG;

typedef struct {
    ble_addr_t addr;
    bool has_ours;
    bool has_theirs;
    struct ble_store_value_sec ours;
    struct ble_store_value_sec theirs;
} aside_t;

// Host task only.
static ble_store_write_fn *store_write; // NimBLE's own, behind the hooks
static ble_store_delete_fn *store_delete;
static bool trusted;
static aka_ble_addr_t trusted_peer;
static bool own_delete; // a deletion we asked for, not a peer
static bool held;       // keys are set aside in NVS

aka_ble_addr_t aka_ble_from_nimble(const ble_addr_t *addr)
{
    aka_ble_addr_t out = {.type = (uint8_t)(addr->type & 1)};
    memcpy(out.val, addr->val, sizeof(out.val));
    return out;
}

ble_addr_t aka_ble_to_nimble(const aka_ble_addr_t *addr)
{
    ble_addr_t out = {.type = addr->type != 0 ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC};
    memcpy(out.val, addr->val, sizeof(out.val));
    return out;
}

void aka_ble_records_trust(const aka_ble_addr_t *peer)
{
    trusted = peer != NULL;
    if (peer != NULL) {
        trusted_peer = *peer;
    }
}

const aka_ble_addr_t *aka_ble_records_trusted(void)
{
    return trusted ? &trusted_peer : NULL;
}

// ---------------- what may be written and deleted ----------------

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
static aka_ble_addr_t peer_of_value(int obj_type, const union ble_store_value *value)
{
    switch (obj_type) {
    case BLE_STORE_OBJ_TYPE_OUR_SEC:
    case BLE_STORE_OBJ_TYPE_PEER_SEC:
        return aka_ble_from_nimble(&value->sec.peer_addr);
    case BLE_STORE_OBJ_TYPE_CCCD:
        return aka_ble_from_nimble(&value->cccd.peer_addr);
    case BLE_STORE_OBJ_TYPE_CSFC:
        return aka_ble_from_nimble(&value->csfc.peer_addr);
    default:
        return (aka_ble_addr_t){0};
    }
}

static aka_ble_addr_t peer_of_key(int obj_type, const union ble_store_key *key)
{
    switch (obj_type) {
    case BLE_STORE_OBJ_TYPE_OUR_SEC:
    case BLE_STORE_OBJ_TYPE_PEER_SEC:
        return aka_ble_from_nimble(&key->sec.peer_addr);
    case BLE_STORE_OBJ_TYPE_CCCD:
        return aka_ble_from_nimble(&key->cccd.peer_addr);
    case BLE_STORE_OBJ_TYPE_CSFC:
        return aka_ble_from_nimble(&key->csfc.peer_addr);
    default:
        return (aka_ble_addr_t){0};
    }
}

// NimBLE stores keys before it says how a pairing went, also for one without a
// passkey, which anyone can do. The records about a device that are not keys
// are written after on_encrypted(), when `trusted` is known.
static int write_record(int obj_type, const union ble_store_value *value)
{
    const aka_ble_record_t record = record_of(obj_type);
    const aka_ble_addr_t peer = peer_of_value(obj_type, value);
    const bool authenticated = record == AKA_BLE_RECORD_KEY && value->sec.authenticated;
    if (aka_ble_policy_store(record, &peer, authenticated, aka_ble_records_trusted())) {
        return store_write(obj_type, value);
    }
    // For refused keys an error, or NimBLE would still hand the device's
    // identity key to the controller.
    return record == AKA_BLE_RECORD_KEY ? BLE_HS_EREJECT : 0;
}

static int delete_record(int obj_type, const union ble_store_key *key)
{
    const aka_ble_addr_t peer = peer_of_key(obj_type, key);
    if (!own_delete &&
        !aka_ble_policy_delete(record_of(obj_type), &peer, aka_ble_records_trusted())) {
        return BLE_HS_ENOENT; // ble_store_util_delete_all() ends on this
    }
    return store_delete(obj_type, key);
}

// The keys only: subscriptions and features stay with the device. The peer's key
// goes first and is written last, so while it is there the keys are whole, also
// after a power cut.
static int delete_keys(const ble_addr_t *addr)
{
    const aka_ble_addr_t peer = aka_ble_from_nimble(addr);
    if (aka_ble_addr_is_nobody(&peer)) {
        return BLE_HS_EINVAL;
    }
    union ble_store_key key = {0};
    key.sec.peer_addr = *addr;
    own_delete = true;
    int rc = ble_store_util_delete_all(BLE_STORE_OBJ_TYPE_PEER_SEC, &key);
    if (rc == 0) {
        rc = ble_store_util_delete_all(BLE_STORE_OBJ_TYPE_OUR_SEC, &key);
    }
    own_delete = false;
    return rc;
}

int aka_ble_records_forget(const aka_ble_addr_t *peer)
{
    if (aka_ble_addr_is_nobody(peer)) {
        return BLE_HS_EINVAL;
    }
    const ble_addr_t addr = aka_ble_to_nimble(peer);
    // The keys first, in that order: cut off by a power loss, our key is still
    // there, and the start finds a forgotten device by it.
    int rc = delete_keys(&addr);
    if (rc == 0) {
        own_delete = true;
        rc = ble_store_util_delete_peer(&addr);
        own_delete = false;
    }
    if (rc != 0) {
        ESP_LOGW(TAG, "keys not deleted rc=%d", rc);
    }
    return rc;
}

// ---------------- the keys of a device that pairs again ----------------

static esp_err_t aside_save(const aside_t *aside)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_SPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(nvs, ASIDE_KEY, aside, sizeof(*aside));
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

// False: there is none.
static bool aside_load(aside_t *aside)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_SPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return false; // never written
    }
    size_t size = sizeof(*aside);
    const esp_err_t err = nvs_get_blob(nvs, ASIDE_KEY, aside, &size);
    nvs_close(nvs);
    return err == ESP_OK && size == sizeof(*aside);
}

void aka_ble_records_keep(void)
{
    if (!held) {
        return;
    }
    held = false;
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_SPACE, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_erase_key(nvs, ASIDE_KEY);
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "old keys not erased rc=%s", esp_err_to_name(err));
    }
}

void aka_ble_records_restore(void)
{
    aside_t aside;
    if (!held || !aside_load(&aside)) {
        return;
    }
    const aka_ble_addr_t peer = aka_ble_from_nimble(&aside.addr);
    const aka_ble_bonds_t list = aka_ble_store_bonds();
    if (aka_ble_bonds_find(&list, &peer) < 0) {
        (void)aka_ble_records_forget(&peer); // forgotten meanwhile; logged there
    } else {
        int rc = delete_keys(&aside.addr);
        if (rc == 0 && aside.has_ours) {
            rc = ble_store_write_our_sec(&aside.ours);
        }
        if (rc == 0 && aside.has_theirs) {
            rc = ble_store_write_peer_sec(&aside.theirs);
        }
        if (rc != 0) {
            ESP_LOGE(TAG, "keys not restored rc=%d", rc);
            held = false; // the copy stays in NVS for the next start
            return;
        }
    }
    aka_ble_records_keep(); // the copy has done its work
}

int aka_ble_records_set_aside(const ble_addr_t *addr)
{
    const struct ble_store_key_sec key = {.peer_addr = *addr};
    aside_t aside = {.addr = *addr};
    aside.has_ours = ble_store_read_our_sec(&key, &aside.ours) == 0;
    aside.has_theirs = ble_store_read_peer_sec(&key, &aside.theirs) == 0;
    const esp_err_t err = aside_save(&aside);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "old keys not set aside rc=%s", esp_err_to_name(err));
        return BLE_HS_ESTORE_FAIL;
    }
    held = true;
    const int rc = delete_keys(addr);
    if (rc != 0) {
        aka_ble_records_restore();
    }
    return rc;
}

void aka_ble_records_recover(void)
{
    aside_t aside;
    held = aside_load(&aside);
    if (!held) {
        return;
    }
    // With keys in place the new pairing had finished.
    const struct ble_store_key_sec key = {.peer_addr = aside.addr};
    struct ble_store_value_sec stored;
    if (ble_store_read_peer_sec(&key, &stored) == 0) {
        aka_ble_records_keep();
    } else {
        aka_ble_records_restore();
    }
}

void aka_ble_records_hook(void)
{
    trusted = false;
    own_delete = false;
    held = false;
    store_write = ble_hs_cfg.store_write_cb;
    store_delete = ble_hs_cfg.store_delete_cb;
    ble_hs_cfg.store_write_cb = write_record;
    ble_hs_cfg.store_delete_cb = delete_record;
}
