// The sound card's class driver for TinyUSB. It is an application driver, so
// that tusb_config.h enables no class and costs no static memory. Packets are
// taken and feedback is sent in the interrupt; the rest runs in the USB task.
#include <stdatomic.h>
#include <string.h>

#include "aka_uac_class.h"
#include "aka_uac_priv.h"
#include "device/usbd_pvt.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "soc/usb_dwc_struct.h"
#include "tusb.h"

#define TAG "usb"
#define EP_BUFFER_BYTES 776 // the largest packet, in whole words
#define CONTROL_DATA_BYTES 8
// The receive FIFO in words for one packet of `bytes`: 13 for SETUP, 1 for the
// global NAK, the packet and its status, 2 per endpoint of the seven.
#define RX_FIFO_WORDS(bytes) (13 + 1 + ((bytes) / 4 + 1) + 2 * 7)
// TinyUSB sizes it for two packets, which only holds packets up to this.
#define TWO_PACKET_MAX 388

static const aka_uac_formats_t *formats;
static const uint8_t *config_desc;
static size_t config_len;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static aka_uac_host_t host;    // under `lock`
static uint32_t generation;    // under `lock`
static aka_uac_ring_t *ring;
static TaskHandle_t feeder;
static bool windows_feedback;
static uint8_t *out_buffer;
static uint8_t *feedback_buffer;
static atomic_int missing_frames;
static atomic_uint dropped;
static uint8_t control_data[CONTROL_DATA_BYTES]; // of the SET request under way

static void set_host(aka_uac_host_t next)
{
    portENTER_CRITICAL(&lock);
    if (next.alt != host.alt || next.rate != host.rate) {
        generation++;
    }
    host = next;
    const uint32_t now = generation;
    portEXIT_CRITICAL(&lock);
    if (ring != NULL) {
        aka_uac_ring_mark(ring, now); // before a packet of the new format comes
    }
}

static aka_uac_host_t get_host(uint32_t *gen)
{
    portENTER_CRITICAL_SAFE(&lock);
    const aka_uac_host_t copy = host;
    if (gen != NULL) {
        *gen = generation;
    }
    portEXIT_CRITICAL_SAFE(&lock);
    return copy;
}

static void wake_feeder(void)
{
    if (feeder != NULL) {
        xTaskNotifyGive(feeder);
    }
}

static bool queue_transfer(uint8_t rhport, uint8_t endpoint, uint8_t *data, uint16_t bytes,
                           bool in_isr)
{
#if TUSB_VERSION_MINOR >= 21
    return usbd_edpt_xfer(rhport, endpoint, data, bytes, in_isr);
#else
    (void)in_isr;
    return usbd_edpt_xfer(rhport, endpoint, data, bytes);
#endif
}

static bool send_feedback(uint8_t rhport, bool in_isr)
{
    portENTER_CRITICAL_SAFE(&lock);
    const uint32_t rate = host.rate;
    portEXIT_CRITICAL_SAFE(&lock);
    const uint32_t value = aka_uac_feedback(rate, atomic_load(&missing_frames));
    const size_t len = aka_uac_feedback_pack(value, windows_feedback, feedback_buffer);
    return queue_transfer(rhport, AKA_UAC_EP_FEEDBACK, feedback_buffer, (uint16_t)len, in_isr);
}

// ---------------- the streaming interface ----------------

// The endpoint descriptor at `address` of alternate setting `alt`.
static const tusb_desc_endpoint_t *find_endpoint(uint8_t alt, uint8_t address)
{
    bool in_alt = false;
    for (size_t at = 0; at + 2 <= config_len && config_desc[at] > 0; at += config_desc[at]) {
        const uint8_t *d = &config_desc[at];
        if (d[1] == TUSB_DESC_INTERFACE) {
            in_alt = d[2] == AKA_UAC_ITF_STREAM && d[3] == alt;
        } else if (in_alt && d[1] == TUSB_DESC_ENDPOINT && d[2] == address) {
            return (const tusb_desc_endpoint_t *)d;
        }
    }
    return NULL;
}

static bool start_endpoints(uint8_t rhport, uint8_t alt)
{
    const tusb_desc_endpoint_t *out = find_endpoint(alt, AKA_UAC_EP_OUT);
    const tusb_desc_endpoint_t *feedback = find_endpoint(alt, AKA_UAC_EP_FEEDBACK);
    if (out == NULL || feedback == NULL || !usbd_edpt_iso_activate(rhport, out)
        || !usbd_edpt_iso_activate(rhport, feedback)) {
        return false;
    }
    usbd_edpt_clear_stall(rhport, AKA_UAC_EP_OUT);
    usbd_edpt_clear_stall(rhport, AKA_UAC_EP_FEEDBACK);
    atomic_store(&missing_frames, 0);
    return queue_transfer(rhport, AKA_UAC_EP_OUT, out_buffer, tu_edpt_packet_size(out), false)
           && send_feedback(rhport, false);
}

static bool set_interface(uint8_t rhport, const tusb_control_request_t *request)
{
    if (tu_u16_low(request->wIndex) != AKA_UAC_ITF_STREAM) {
        return tud_control_status(rhport, request); // the control interface has one setting
    }
    aka_uac_host_t next = get_host(NULL);
    if (!aka_uac_ctrl_alt(next, request->wValue, &next)) {
        return false;
    }
    set_host(next); // first: a packet's interrupt asks for it
    if (next.alt != 0 && !start_endpoints(rhport, next.alt)) {
        ESP_LOGE(TAG, "uac endpoints not started alt=%u", (unsigned)next.alt);
        next.alt = 0;
        set_host(next);
        return false;
    }
    wake_feeder();
    return tud_control_status(rhport, request);
}

// ---------------- control requests ----------------

static bool get_request(uint8_t rhport, const tusb_control_request_t *request, aka_uac_req_t req)
{
    static uint8_t answer[AKA_UAC_CONTROL_MAX];
    const size_t len = aka_uac_ctrl_get(formats, get_host(NULL), req, answer, sizeof(answer));
    return len > 0 && tud_control_xfer(rhport, request, answer, (uint16_t)len);
}

static bool class_request(uint8_t rhport, uint8_t stage, const tusb_control_request_t *request)
{
    const aka_uac_req_t req = {
        .request = request->bRequest, .value = request->wValue, .index = request->wIndex};
    if (request->bmRequestType_bit.recipient != TUSB_REQ_RCPT_INTERFACE
        || tu_u16_low(request->wIndex) != AKA_UAC_ITF_CONTROL) {
        return false;
    }
    if (request->bmRequestType_bit.direction == TUSB_DIR_IN) {
        return stage != CONTROL_STAGE_SETUP || get_request(rhport, request, req);
    }
    if (stage == CONTROL_STAGE_SETUP) {
        return request->wLength > 0 && request->wLength <= sizeof(control_data)
               && tud_control_xfer(rhport, request, control_data, request->wLength);
    }
    if (stage != CONTROL_STAGE_DATA) {
        return true;
    }
    aka_uac_host_t next = get_host(NULL);
    if (!aka_uac_ctrl_set(formats, next, req, control_data, request->wLength, &next)) {
        return false;
    }
    set_host(next);
    wake_feeder();
    return true;
}

// ---------------- the class driver ----------------

static void driver_init(void) {}

static bool driver_deinit(void)
{
    return true;
}

// A bus reset: a host is new to us.
static void driver_reset(uint8_t rhport)
{
    (void)rhport;
    set_host(aka_uac_host_default());
    wake_feeder();
}

static bool prepare_fifos(uint8_t rhport)
{
    if (!usbd_edpt_iso_alloc(rhport, AKA_UAC_EP_FEEDBACK, AKA_UAC_FEEDBACK_BYTES)) {
        return false;
    }
    const uint16_t packet = aka_uac_packet_bytes(&formats->alt[0]); // the largest
    if (packet <= TWO_PACKET_MAX) {
        return usbd_edpt_iso_alloc(rhport, AKA_UAC_EP_OUT, packet);
    }
    // One packet's worth: the interrupt empties the FIFO long before the next
    // one, a millisecond later. The transmit FIFOs sit above it.
    const uint32_t words = RX_FIFO_WORDS(packet);
    if (words > USB_DWC.dieptxf_regs[0].inepntxfstaddr) {
        return false;
    }
    USB_DWC.grxfsiz_reg.rxfdep = words;
    return true;
}

static uint16_t driver_open(uint8_t rhport, const tusb_desc_interface_t *interface,
                            uint16_t max_len)
{
    if (interface->bInterfaceClass != TUSB_CLASS_AUDIO
        || interface->bInterfaceNumber != AKA_UAC_ITF_CONTROL
        || interface->bInterfaceProtocol != 0x20) {
        return 0;
    }
    // The control interface and every setting of the streaming interface.
    const uint8_t *d = (const uint8_t *)interface;
    uint16_t length = 0;
    while (length + 2 <= max_len && d[length] > 0
           && d[length + 1] != TUSB_DESC_INTERFACE_ASSOCIATION
           && (d[length + 1] != TUSB_DESC_INTERFACE || d[length + 2] <= AKA_UAC_ITF_STREAM)) {
        length = (uint16_t)(length + d[length]);
    }
    if (!prepare_fifos(rhport)) {
        ESP_LOGE(TAG, "uac no FIFO for the stream");
        return 0;
    }
    return length;
}

static bool driver_control(uint8_t rhport, uint8_t stage, const tusb_control_request_t *request)
{
    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS) {
        return class_request(rhport, stage, request);
    }
    if (request->bmRequestType_bit.type != TUSB_REQ_TYPE_STANDARD) {
        return false;
    }
    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }
    if (request->bRequest == TUSB_REQ_SET_INTERFACE) {
        return set_interface(rhport, request);
    }
    if (request->bRequest == TUSB_REQ_GET_INTERFACE) {
        static uint8_t setting;
        setting = tu_u16_low(request->wIndex) == AKA_UAC_ITF_STREAM ? get_host(NULL).alt : 0;
        return tud_control_xfer(rhport, request, &setting, 1);
    }
    return false;
}

static bool driver_xfer(uint8_t rhport, uint8_t endpoint, xfer_result_t result, uint32_t bytes)
{
    (void)rhport;
    (void)endpoint;
    (void)result;
    (void)bytes;
    return true; // all of it happens in driver_xfer_isr()
}

// A packet arrived, or feedback was taken: the endpoint is armed again at once.
static bool driver_xfer_isr(uint8_t rhport, uint8_t endpoint, xfer_result_t result, uint32_t bytes)
{
    const aka_uac_host_t now = get_host(NULL);
    if (now.alt == 0 || now.alt > AKA_UAC_ALTS) {
        return true;
    }
    if (endpoint == AKA_UAC_EP_FEEDBACK) {
        (void)send_feedback(rhport, true);
        return true;
    }
    const uint32_t frame = 2u * formats->alt[now.alt - 1].subslot;
    const uint32_t whole = bytes - bytes % frame;
    if (result == XFER_RESULT_SUCCESS && whole > 0 && whole <= EP_BUFFER_BYTES
        && !aka_uac_ring_push(ring, out_buffer, whole)) {
        atomic_fetch_add(&dropped, 1);
    }
    (void)queue_transfer(rhport, AKA_UAC_EP_OUT, out_buffer,
                         aka_uac_packet_bytes(&formats->alt[now.alt - 1]), true);
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(feeder, &woken);
    portYIELD_FROM_ISR(woken);
    return true;
}

static const usbd_class_driver_t DRIVER = {
    .name = "aka_uac",
    .init = driver_init,
    .deinit = driver_deinit,
    .reset = driver_reset,
    .open = driver_open,
    .control_xfer_cb = driver_control,
    .xfer_cb = driver_xfer,
    .xfer_isr = driver_xfer_isr,
};

// ---------------- what the rest of the component uses ----------------

esp_err_t aka_uac_class_start(const aka_uac_class_config_t *config)
{
    out_buffer = heap_caps_aligned_alloc(4, EP_BUFFER_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    feedback_buffer = heap_caps_aligned_alloc(4, AKA_UAC_FEEDBACK_BYTES,
                                              MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (out_buffer == NULL || feedback_buffer == NULL) {
        aka_uac_class_stop();
        return ESP_ERR_NO_MEM;
    }
    formats = config->formats;
    config_desc = config->config_desc;
    config_len = config->config_len;
    ring = config->ring;
    feeder = config->feeder;
    windows_feedback = config->windows;
    atomic_store(&missing_frames, 0);
    atomic_store(&dropped, 0);
    set_host(aka_uac_host_default());
    return ESP_OK;
}

// Only once TinyUSB is down: the interrupt uses the buffers.
void aka_uac_class_stop(void)
{
    heap_caps_free(out_buffer);
    heap_caps_free(feedback_buffer);
    out_buffer = NULL;
    feedback_buffer = NULL;
    feeder = NULL;
}

const usbd_class_driver_t *aka_uac_class_driver(void)
{
    return &DRIVER;
}

aka_uac_host_t aka_uac_class_host(uint32_t *gen)
{
    return get_host(gen);
}

uint32_t aka_uac_class_dropped(void)
{
    return atomic_load(&dropped);
}

void aka_uac_class_set_missing(int32_t frames)
{
    atomic_store(&missing_frames, frames);
}
