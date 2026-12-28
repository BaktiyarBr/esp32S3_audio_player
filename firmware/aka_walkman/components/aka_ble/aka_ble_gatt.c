// The firmware update service (docs/ble.md). Every write comes from a paired
// device over an encrypted, authenticated link. The transfer lives in the host
// task; other tasks only send statuses.
#include <string.h>

#include "aka_ble_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#define TICK_MS 1000
#define US_PER_MS 1000
#define CONTROL_BYTES AKA_BLE_DFU_START_BYTES

static const char *TAG = AKA_BLE_TAG;

// 7d2a000N-5c1e-4b8a-9f3e-a1c4b0e2d5f6, least significant byte first.
#define UUID_OF(n)                                                                             \
    BLE_UUID128_INIT(0xf6, 0xd5, 0xe2, 0xb0, 0xc4, 0xa1, 0x3e, 0x9f, 0x8a, 0x4b, 0x1e, 0x5c, \
                     (n), 0x00, 0x2a, 0x7d)

static const ble_uuid128_t SERVICE_UUID = UUID_OF(0x01);
static const ble_uuid128_t CONTROL_UUID = UUID_OF(0x02);
static const ble_uuid128_t DATA_UUID = UUID_OF(0x03);

#define WRITTEN_BYTES \
    (AKA_BLE_DFU_PACKET_BYTES > CONTROL_BYTES ? AKA_BLE_DFU_PACKET_BYTES : CONTROL_BYTES)

// The transfer and the buffer for one write, in PSRAM while the stack runs.
typedef struct {
    aka_ble_dfu_t dfu;
    uint8_t written[WRITTEN_BYTES];
} session_t;

// Host task only.
static session_t *session;
static int shown_percent;
static struct ble_npl_callout tick;
static struct ble_npl_event installed;

static uint16_t control_handle;
static uint16_t connection = AKA_BLE_NO_CONNECTION; // guarded by mux
static uint8_t last_status[AKA_BLE_DFU_STATUS_BYTES];
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

static aka_ble_dfu_code_t accept(void *ctx, const aka_ble_dfu_start_t *start)
{
    (void)ctx;
    return aka_ble_install_check(start);
}

static uint8_t *alloc_image(void *ctx, size_t bytes)
{
    (void)ctx;
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void release_image(void *ctx, uint8_t *image)
{
    (void)ctx;
    heap_caps_free(image);
}

static const aka_ble_dfu_port_t PORT = {
    .accept = accept, .alloc = alloc_image, .release = release_image};

void aka_ble_gatt_notify(const aka_ble_dfu_status_t *status)
{
    uint8_t bytes[AKA_BLE_DFU_STATUS_BYTES];
    aka_ble_dfu_status_bytes(status, bytes);
    portENTER_CRITICAL(&mux);
    memcpy(last_status, bytes, sizeof(last_status));
    const uint16_t to = connection;
    portEXIT_CRITICAL(&mux);
    // Statuses go only to a device that may also read them.
    struct ble_gap_conn_desc desc;
    if (to == AKA_BLE_NO_CONNECTION || ble_gap_conn_find(to, &desc) != 0
        || !desc.sec_state.authenticated) {
        return;
    }
    struct os_mbuf *buffer = ble_hs_mbuf_from_flat(bytes, sizeof(bytes));
    // Fails if the device has not subscribed or is gone; it can read instead.
    const int rc = buffer == NULL ? BLE_HS_ENOMEM
                                  : ble_gatts_notify_custom(to, control_handle, buffer);
    if (rc != 0) {
        ESP_LOGD(TAG, "status not sent rc=%d", rc);
    }
}

static void send(const aka_ble_dfu_status_t *status)
{
    if (status->type != AKA_BLE_DFU_NOTHING) {
        aka_ble_gatt_notify(status);
    }
}

// The transfer is over without an install.
static void gave_up(const char *why)
{
    shown_percent = -1;
    ESP_LOGW(TAG, "update %s, partial image discarded", why);
    aka_ble_post_update(AKA_BLE_UPDATE_FAILED, 0);
}

static void on_tick(struct ble_npl_event *event)
{
    (void)event;
    if (aka_ble_dfu_tick(&session->dfu, &PORT, now_ms())) {
        const aka_ble_dfu_status_t status = {.type = AKA_BLE_DFU_ERROR,
                                             .code = AKA_BLE_DFU_TIMED_OUT};
        send(&status);
        gave_up("timed out");
    }
    ble_npl_callout_reset(&tick, ble_npl_time_ms_to_ticks32(TICK_MS));
}

static void show_percent(void)
{
    const int percent = aka_ble_dfu_percent(&session->dfu);
    if (session->dfu.phase == AKA_BLE_DFU_RECEIVING && percent != shown_percent) {
        shown_percent = percent;
        aka_ble_post_update(AKA_BLE_UPDATE_RECEIVING, percent);
    }
}

static void log_control(const aka_ble_dfu_status_t *status, aka_ble_dfu_phase_t before)
{
    if (status->type == AKA_BLE_DFU_READY) {
        ESP_LOGI(TAG, "update start size=%u version=%s from=%u", (unsigned)session->dfu.start.size,
                 session->dfu.start.version, (unsigned)status->offset);
    } else if (status->type == AKA_BLE_DFU_ERROR) {
        ESP_LOGW(TAG, "update refused code=%u", status->code);
    }
    // Aborted, or replaced by a request that was refused.
    if (before == AKA_BLE_DFU_RECEIVING && session->dfu.phase == AKA_BLE_DFU_IDLE) {
        gave_up(status->type == AKA_BLE_DFU_ABORTED ? "aborted" : "replaced");
    }
}

static void on_control(const uint8_t *bytes, size_t len)
{
    const aka_ble_dfu_phase_t before = session->dfu.phase;
    bool install = false;
    aka_ble_dfu_status_t status = aka_ble_dfu_control(&session->dfu, &PORT, bytes, len, now_ms(),
                                                      &install);
    log_control(&status, before);
    if (!install) {
        send(&status);
        show_percent();
        return;
    }
    ESP_LOGI(TAG, "update received size=%u", (unsigned)session->dfu.start.size);
    send(&status); // before the installer can report
    if (aka_ble_install_start(session->dfu.image, &session->dfu.start) != ESP_OK) {
        status = (aka_ble_dfu_status_t){.type = AKA_BLE_DFU_ERROR, .code = AKA_BLE_DFU_NO_MEMORY};
        send(&status);
        aka_ble_dfu_reset(&session->dfu, &PORT);
        gave_up("not installed");
    }
}

static void on_data(const uint8_t *bytes, size_t len)
{
    const aka_ble_dfu_status_t status = aka_ble_dfu_data(&session->dfu, bytes, len, now_ms());
    if (status.type == AKA_BLE_DFU_RESEND) {
        ESP_LOGI(TAG, "update resend from=%u", (unsigned)status.offset);
    }
    send(&status);
    show_percent();
}

static int append_status(struct os_mbuf *out)
{
    uint8_t bytes[AKA_BLE_DFU_STATUS_BYTES];
    portENTER_CRITICAL(&mux);
    memcpy(bytes, last_status, sizeof(bytes));
    portEXIT_CRITICAL(&mux);
    return os_mbuf_append(out, bytes, sizeof(bytes)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

// `arg` is non-NULL for the data characteristic.
static int access_update(uint16_t conn, uint16_t handle, struct ble_gatt_access_ctxt *ctxt,
                         void *arg)
{
    (void)handle;
    if (!aka_ble_stack_allows(conn)) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        return append_status(ctxt->om);
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    uint8_t *written = session->written;
    uint16_t len = 0;
    if (ble_hs_mbuf_to_flat(ctxt->om, written, sizeof(session->written), &len) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (arg != NULL) {
        on_data(written, len);
    } else {
        on_control(written, len);
    }
    return 0;
}

// Both const, so they stay in flash.
static const struct ble_gatt_chr_def CHARACTERISTICS[] = {
    {
        .uuid = &CONTROL_UUID.u,
        .access_cb = access_update,
        .val_handle = &control_handle,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN
                 | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN
                 | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC
                 | BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN,
    },
    {
        .uuid = &DATA_UUID.u,
        .access_cb = access_update,
        .arg = (void *)1,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC
                 | BLE_GATT_CHR_F_WRITE_AUTHEN,
    },
    {0},
};

static const struct ble_gatt_svc_def SERVICES[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE_UUID.u,
        .characteristics = CHARACTERISTICS,
    },
    {0},
};

const ble_uuid128_t *aka_ble_gatt_service_uuid(void)
{
    return &SERVICE_UUID;
}

int aka_ble_gatt_register(void)
{
    ble_svc_gap_init();
    ble_svc_gatt_init();
    int rc = ble_gatts_count_cfg(SERVICES);
    if (rc == 0) {
        rc = ble_gatts_add_svcs(SERVICES);
    }
    return rc == 0 ? ble_svc_gap_device_name_set(AKA_BLE_DEVICE_NAME) : rc;
}

static void on_installed(struct ble_npl_event *event)
{
    (void)event;
    aka_ble_dfu_reset(&session->dfu, &PORT);
    shown_percent = -1;
}

void aka_ble_gatt_install_finished(void)
{
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &installed);
}

bool aka_ble_gatt_started(void)
{
    session = heap_caps_calloc(1, sizeof(*session), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (session == NULL) {
        return false;
    }
    const aka_ble_dfu_status_t idle = {.type = AKA_BLE_DFU_NOTHING};
    aka_ble_gatt_notify(&idle);
    shown_percent = -1;
    ble_npl_event_init(&installed, on_installed, NULL);
    ble_npl_callout_init(&tick, nimble_port_get_dflt_eventq(), on_tick, NULL);
    ble_npl_callout_reset(&tick, ble_npl_time_ms_to_ticks32(TICK_MS));
    return true;
}

void aka_ble_gatt_connected(uint16_t conn)
{
    portENTER_CRITICAL(&mux);
    connection = conn;
    portEXIT_CRITICAL(&mux);
}

void aka_ble_gatt_disconnected(void)
{
    aka_ble_gatt_connected(AKA_BLE_NO_CONNECTION);
    aka_ble_dfu_disconnected(&session->dfu, now_ms());
}

void aka_ble_gatt_stopped(void)
{
    if (session == NULL) {
        return; // never started
    }
    ble_npl_callout_stop(&tick);
    ble_npl_callout_deinit(&tick);
    ble_npl_event_deinit(&installed);
    aka_ble_gatt_connected(AKA_BLE_NO_CONNECTION);
    if (session->dfu.phase != AKA_BLE_DFU_IDLE) {
        gave_up("stopped");
    }
    aka_ble_dfu_reset(&session->dfu, &PORT);
    heap_caps_free(session);
    session = NULL;
}
