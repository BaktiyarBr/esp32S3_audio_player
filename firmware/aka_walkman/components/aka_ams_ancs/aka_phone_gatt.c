// Discovery, one service after the other, and the queue of writes. NimBLE's
// callbacks run in the host task. A generation number, passed as the callback's
// argument, tells an answer to an earlier connection from one that counts.
#include <string.h>

#include "aka_phone_gatt.h"
#include "esp_log.h"
#include "host/ble_hs.h"

static const char *TAG = "ams";

// Apple's UUIDs, least significant byte first.
static const ble_uuid128_t AMS_SERVICE = BLE_UUID128_INIT(
    0xdc, 0xf8, 0x55, 0xad, 0x02, 0xc5, 0xf4, 0x8e, 0x3a, 0x43, 0x36, 0x0f, 0x2b, 0x50, 0xd3,
    0x89);
static const ble_uuid128_t AMS_COMMAND = BLE_UUID128_INIT(
    0xc2, 0x51, 0xca, 0xf7, 0x56, 0x0e, 0xdf, 0xb8, 0x8a, 0x4a, 0xb1, 0x57, 0xd8, 0x81, 0x3c,
    0x9b);
static const ble_uuid128_t AMS_UPDATE = BLE_UUID128_INIT(
    0x02, 0xc1, 0x96, 0xba, 0x92, 0xbb, 0x0c, 0x9a, 0x1f, 0x41, 0x8d, 0x80, 0xce, 0xab, 0x7c,
    0x2f);
static const ble_uuid128_t ANCS_SERVICE = BLE_UUID128_INIT(
    0xd0, 0x00, 0x2d, 0x12, 0x1e, 0x4b, 0x0f, 0xa4, 0x99, 0x4e, 0xce, 0xb5, 0x31, 0xf4, 0x05,
    0x79);
static const ble_uuid128_t ANCS_SOURCE = BLE_UUID128_INIT(
    0xbd, 0x1d, 0xa2, 0x99, 0xe6, 0x25, 0x58, 0x8c, 0xd9, 0x42, 0x01, 0x63, 0x0d, 0x12, 0xbf,
    0x9f);
static const ble_uuid128_t ANCS_CONTROL = BLE_UUID128_INIT(
    0xd9, 0xd9, 0xaa, 0xfd, 0xbd, 0x9b, 0x21, 0x98, 0xa8, 0x49, 0xe1, 0x45, 0xf3, 0xd8, 0xd1,
    0x69);
static const ble_uuid128_t ANCS_DATA = BLE_UUID128_INIT(
    0xfb, 0x7b, 0x7c, 0xce, 0x6a, 0xb3, 0x44, 0xbe, 0xb5, 0x4b, 0xd6, 0x24, 0xe9, 0xc6, 0xea,
    0x22);
static const ble_uuid16_t GATT_SERVICE = BLE_UUID16_INIT(0x1801);
static const ble_uuid16_t SERVICE_CHANGED = BLE_UUID16_INIT(0x2a05);

#define SERVICES 3

static const ble_uuid_t *const SERVICE_UUIDS[SERVICES] = {&AMS_SERVICE.u, &ANCS_SERVICE.u,
                                                          &GATT_SERVICE.u};
static const ble_uuid_t *const CHR_UUIDS[AKA_PHONE_CHR_COUNT] = {
    [AKA_PHONE_AMS_COMMAND] = &AMS_COMMAND.u,
    [AKA_PHONE_AMS_UPDATE] = &AMS_UPDATE.u,
    [AKA_PHONE_ANCS_SOURCE] = &ANCS_SOURCE.u,
    [AKA_PHONE_ANCS_CONTROL] = &ANCS_CONTROL.u,
    [AKA_PHONE_ANCS_DATA] = &ANCS_DATA.u,
    [AKA_PHONE_SERVICE_CHANGED] = &SERVICE_CHANGED.u,
};

// Host task only. Where each found characteristic's descriptors end.
static uint16_t limits[AKA_PHONE_CHR_COUNT];
static int open_chr = -1; // the last one found, until the next shows its end
static uint32_t generations;

static aka_phone_gatt_t *current(void *arg)
{
    aka_phone_gatt_t *gatt = aka_phone_gatt_state();
    return gatt != NULL && gatt->generation == (uint32_t)(uintptr_t)arg ? gatt : NULL;
}

static void *generation_arg(const aka_phone_gatt_t *gatt)
{
    return (void *)(uintptr_t)gatt->generation;
}

static void next_service(aka_phone_gatt_t *gatt, uint16_t connection);

static int on_descriptor(uint16_t connection, const struct ble_gatt_error *error,
                         uint16_t chr_handle, const struct ble_gatt_dsc *dsc, void *arg)
{
    (void)chr_handle;
    aka_phone_gatt_t *gatt = current(arg);
    if (gatt == NULL) {
        return BLE_HS_EDONE;
    }
    if (error->status != 0) {
        next_service(gatt, connection);
        return 0;
    }
    if (ble_uuid_u16(&dsc->uuid.u) != BLE_GATT_DSC_CLT_CFG_UUID16) {
        return 0;
    }
    for (int i = 0; i < AKA_PHONE_CHR_COUNT; i++) {
        aka_phone_chr_t *chr = &gatt->chr[i];
        if (chr->value != 0 && dsc->handle > chr->value && dsc->handle <= limits[i]) {
            chr->config = dsc->handle;
        }
    }
    return 0;
}

static int on_characteristic(uint16_t connection, const struct ble_gatt_error *error,
                             const struct ble_gatt_chr *chr, void *arg)
{
    aka_phone_gatt_t *gatt = current(arg);
    if (gatt == NULL) {
        return BLE_HS_EDONE;
    }
    if (error->status == 0) {
        if (open_chr >= 0) {
            limits[open_chr] = chr->def_handle - 1;
            open_chr = -1;
        }
        for (int i = 0; i < AKA_PHONE_CHR_COUNT; i++) {
            if (ble_uuid_cmp(&chr->uuid.u, CHR_UUIDS[i]) == 0) {
                gatt->chr[i].value = chr->val_handle;
                limits[i] = gatt->end;
                open_chr = i;
            }
        }
        return 0;
    }
    if (error->status != BLE_HS_EDONE ||
        ble_gattc_disc_all_dscs(connection, gatt->start, gatt->end, on_descriptor, arg) != 0) {
        next_service(gatt, connection);
    }
    return 0;
}

static int on_service(uint16_t connection, const struct ble_gatt_error *error,
                      const struct ble_gatt_svc *service, void *arg)
{
    aka_phone_gatt_t *gatt = current(arg);
    if (gatt == NULL) {
        return BLE_HS_EDONE;
    }
    if (error->status == 0) {
        gatt->start = service->start_handle;
        gatt->end = service->end_handle;
        return 0;
    }
    open_chr = -1;
    if (error->status != BLE_HS_EDONE || gatt->start == 0 ||
        ble_gattc_disc_all_chrs(connection, gatt->start, gatt->end, on_characteristic, arg) !=
            0) {
        next_service(gatt, connection);
    }
    return 0;
}

// Starts on the service after the current one, or reports what there is.
static void next_service(aka_phone_gatt_t *gatt, uint16_t connection)
{
    while (++gatt->service < SERVICES) {
        gatt->start = 0;
        gatt->end = 0;
        const int rc = ble_gattc_disc_svc_by_uuid(connection, SERVICE_UUIDS[gatt->service],
                                                  on_service, generation_arg(gatt));
        if (rc == 0) {
            return;
        }
        ESP_LOGW(TAG, "discovery rc=%d", rc);
    }
    aka_phone_discovered();
}

void aka_phone_gatt_reset(aka_phone_gatt_t *gatt)
{
    *gatt = (aka_phone_gatt_t){.generation = ++generations};
}

void aka_phone_gatt_discover(aka_phone_gatt_t *gatt, uint16_t connection)
{
    aka_phone_gatt_reset(gatt);
    gatt->service = -1;
    next_service(gatt, connection);
}

// ---------------- writes ----------------

static void send_first(aka_phone_gatt_t *gatt);

// The first write is over; the next one goes.
static void written(aka_phone_gatt_t *gatt, int status)
{
    const aka_phone_write_tag_t tag = gatt->writes[gatt->first].tag;
    gatt->first = (gatt->first + 1) % AKA_PHONE_WRITES_MAX;
    gatt->count--;
    gatt->busy = false;
    const uint32_t generation = gatt->generation;
    aka_phone_written(tag, status);
    gatt = aka_phone_gatt_state(); // the answer may have reset everything
    if (gatt != NULL && gatt->generation == generation) {
        send_first(gatt);
    }
}

static int on_written(uint16_t connection, const struct ble_gatt_error *error,
                      struct ble_gatt_attr *attribute, void *arg)
{
    (void)connection;
    (void)attribute;
    aka_phone_gatt_t *gatt = current(arg);
    if (gatt != NULL && gatt->busy) {
        written(gatt, error->status);
    }
    return 0;
}

static void send_first(aka_phone_gatt_t *gatt)
{
    if (gatt->busy || gatt->count == 0) {
        return;
    }
    const aka_phone_write_t *write = &gatt->writes[gatt->first];
    gatt->busy = true;
    const int rc = ble_gattc_write_flat(aka_phone_connection(), write->handle, write->data,
                                        write->length, on_written, generation_arg(gatt));
    if (rc != 0) {
        written(gatt, rc);
    }
}

bool aka_phone_gatt_write(uint16_t handle, aka_phone_write_tag_t tag, const void *data,
                          size_t length)
{
    aka_phone_gatt_t *gatt = aka_phone_gatt_state();
    if (gatt == NULL || handle == 0 || length > AKA_PHONE_WRITE_BYTES ||
        gatt->count >= AKA_PHONE_WRITES_MAX) {
        return false;
    }
    aka_phone_write_t *write =
        &gatt->writes[(gatt->first + gatt->count) % AKA_PHONE_WRITES_MAX];
    write->handle = handle;
    write->tag = (uint8_t)tag;
    write->length = (uint8_t)length;
    memcpy(write->data, data, length);
    gatt->count++;
    send_first(gatt);
    return true;
}
