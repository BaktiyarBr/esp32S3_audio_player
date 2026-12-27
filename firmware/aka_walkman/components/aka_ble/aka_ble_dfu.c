#include <string.h>

#include "aka_ble_dfu.h"

#define CRC_INIT 0xFFFFu
#define CRC_POLY 0x1021u
#define OFFSET_BYTES 4

#define SIZE_AT 1
#define SHA_AT (SIZE_AT + 4)
#define VERSION_AT (SHA_AT + AKA_BLE_DFU_SHA_BYTES)
#define SIG_AT (VERSION_AT + AKA_BLE_DFU_VERSION_BYTES)

uint16_t aka_ble_dfu_crc16(uint16_t crc, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)(data[i] << 8);
        for (int bit = 0; bit < 8; bit++) {
            const unsigned shifted = (unsigned)crc << 1;
            crc = (uint16_t)((crc & 0x8000u) != 0 ? shifted ^ CRC_POLY : shifted);
        }
    }
    return crc;
}

static uint32_t read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 |
           (uint32_t)bytes[3] << 24;
}

void aka_ble_dfu_status_bytes(const aka_ble_dfu_status_t *status,
                              uint8_t out[AKA_BLE_DFU_STATUS_BYTES])
{
    out[0] = status->type;
    out[1] = status->code;
    for (int i = 0; i < 4; i++) {
        out[2 + i] = (uint8_t)(status->offset >> (8 * i));
    }
}

static aka_ble_dfu_status_t nothing(void)
{
    return (aka_ble_dfu_status_t){.type = AKA_BLE_DFU_NOTHING};
}

static aka_ble_dfu_status_t reply(aka_ble_dfu_type_t type, uint32_t offset)
{
    return (aka_ble_dfu_status_t){.type = (uint8_t)type, .offset = offset};
}

static aka_ble_dfu_status_t error(aka_ble_dfu_code_t code)
{
    return (aka_ble_dfu_status_t){.type = AKA_BLE_DFU_ERROR, .code = (uint8_t)code};
}

void aka_ble_dfu_reset(aka_ble_dfu_t *dfu, const aka_ble_dfu_port_t *port)
{
    if (dfu->image != NULL) {
        port->release(port->ctx, dfu->image);
    }
    memset(dfu, 0, sizeof(*dfu));
}

static void parse_start(const uint8_t *bytes, aka_ble_dfu_start_t *out)
{
    memset(out, 0, sizeof(*out));
    out->size = read_u32(bytes + SIZE_AT);
    memcpy(out->sha256, bytes + SHA_AT, sizeof(out->sha256));
    memcpy(out->version, bytes + VERSION_AT, AKA_BLE_DFU_VERSION_BYTES);
    memcpy(out->sig, bytes + SIG_AT, sizeof(out->sig));
}

static bool same_image(const aka_ble_dfu_start_t *a, const aka_ble_dfu_start_t *b)
{
    return a->size == b->size && memcmp(a->sha256, b->sha256, sizeof(a->sha256)) == 0 &&
           strcmp(a->version, b->version) == 0 && memcmp(a->sig, b->sig, sizeof(a->sig)) == 0;
}

// The same image as before goes on where it was; another one replaces it.
static aka_ble_dfu_status_t begin(aka_ble_dfu_t *dfu, const aka_ble_dfu_port_t *port,
                                  const uint8_t *bytes, uint32_t now_ms)
{
    aka_ble_dfu_start_t start;
    parse_start(bytes, &start);
    if (dfu->phase == AKA_BLE_DFU_RECEIVING && same_image(&dfu->start, &start)) {
        dfu->progress_ms = now_ms;
        dfu->asked = AKA_BLE_DFU_NONE;
        dfu->acked = dfu->received;
        return reply(AKA_BLE_DFU_READY, dfu->received);
    }
    aka_ble_dfu_reset(dfu, port);
    if (start.size == 0) {
        return error(AKA_BLE_DFU_SIZE_MISMATCH);
    }
    const aka_ble_dfu_code_t code = port->accept(port->ctx, &start);
    if (code != AKA_BLE_DFU_OK) {
        return error(code);
    }
    uint8_t *image = port->alloc(port->ctx, start.size);
    if (image == NULL) {
        return error(AKA_BLE_DFU_NO_MEMORY);
    }
    dfu->phase = AKA_BLE_DFU_RECEIVING;
    dfu->start = start;
    dfu->image = image;
    dfu->asked = AKA_BLE_DFU_NONE;
    dfu->progress_ms = now_ms;
    return reply(AKA_BLE_DFU_READY, 0);
}

static aka_ble_dfu_status_t finish(aka_ble_dfu_t *dfu, bool *install)
{
    if (dfu->phase != AKA_BLE_DFU_RECEIVING) {
        return error(AKA_BLE_DFU_NOT_STARTED);
    }
    if (dfu->received < dfu->start.size) {
        return reply(AKA_BLE_DFU_RESEND, dfu->received);
    }
    dfu->phase = AKA_BLE_DFU_INSTALL;
    *install = true;
    return (aka_ble_dfu_status_t){.type = AKA_BLE_DFU_INSTALLING};
}

aka_ble_dfu_status_t aka_ble_dfu_control(aka_ble_dfu_t *dfu, const aka_ble_dfu_port_t *port,
                                         const uint8_t *bytes, size_t len, uint32_t now_ms,
                                         bool *install)
{
    *install = false;
    if (len == 0) {
        return error(AKA_BLE_DFU_BAD_COMMAND);
    }
    // Nothing changes an image that is being installed.
    if (dfu->phase == AKA_BLE_DFU_INSTALL) {
        return error(AKA_BLE_DFU_BUSY);
    }
    if (bytes[0] == AKA_BLE_DFU_OP_START && len == AKA_BLE_DFU_START_BYTES) {
        return begin(dfu, port, bytes, now_ms);
    }
    if (bytes[0] == AKA_BLE_DFU_OP_ABORT && len == 1) {
        aka_ble_dfu_reset(dfu, port);
        return reply(AKA_BLE_DFU_ABORTED, 0);
    }
    if (bytes[0] == AKA_BLE_DFU_OP_FINISH && len == 1) {
        dfu->progress_ms = now_ms;
        return finish(dfu, install);
    }
    return error(AKA_BLE_DFU_BAD_COMMAND);
}

static bool chunk_ok(const aka_ble_dfu_t *dfu, const uint8_t *bytes, size_t len)
{
    if (len <= AKA_BLE_DFU_DATA_HEADER_BYTES || len > AKA_BLE_DFU_PACKET_BYTES) {
        return false;
    }
    const uint32_t offset = read_u32(bytes);
    const size_t data = len - AKA_BLE_DFU_DATA_HEADER_BYTES;
    if (offset > dfu->start.size || data > dfu->start.size - offset) {
        return false;
    }
    uint16_t crc = aka_ble_dfu_crc16(CRC_INIT, bytes, OFFSET_BYTES);
    crc = aka_ble_dfu_crc16(crc, bytes + AKA_BLE_DFU_DATA_HEADER_BYTES, data);
    return bytes[4] == (uint8_t)crc && bytes[5] == (uint8_t)(crc >> 8);
}

static aka_ble_dfu_status_t ask_again(aka_ble_dfu_t *dfu)
{
    dfu->asked = dfu->received;
    return reply(AKA_BLE_DFU_RESEND, dfu->received);
}

aka_ble_dfu_status_t aka_ble_dfu_data(aka_ble_dfu_t *dfu, const uint8_t *bytes, size_t len,
                                      uint32_t now_ms)
{
    if (dfu->phase != AKA_BLE_DFU_RECEIVING) {
        const bool told = dfu->told_idle;
        dfu->told_idle = true;
        return told || dfu->phase != AKA_BLE_DFU_IDLE ? nothing() : error(AKA_BLE_DFU_NOT_STARTED);
    }
    const bool has_offset = len >= OFFSET_BYTES;
    const uint32_t offset = has_offset ? read_u32(bytes) : 0;
    if (!chunk_ok(dfu, bytes, len)) {
        // The next one in line is asked for every time: it is the resent one.
        const bool next = has_offset && offset == dfu->received;
        const bool stale = has_offset && offset < dfu->received;
        return stale || (!next && dfu->asked == dfu->received) ? nothing() : ask_again(dfu);
    }
    if (offset < dfu->received) {
        // The sender went back too far: tell it where the transfer is.
        return reply(AKA_BLE_DFU_ACK, dfu->received);
    }
    if (offset > dfu->received) { // one is missing
        return dfu->asked == dfu->received ? nothing() : ask_again(dfu);
    }
    const size_t data = len - AKA_BLE_DFU_DATA_HEADER_BYTES;
    memcpy(dfu->image + offset, bytes + AKA_BLE_DFU_DATA_HEADER_BYTES, data);
    dfu->received += (uint32_t)data;
    dfu->asked = AKA_BLE_DFU_NONE;
    dfu->progress_ms = now_ms;
    if (dfu->received < dfu->start.size && dfu->received - dfu->acked < AKA_BLE_DFU_ACK_BYTES) {
        return nothing();
    }
    dfu->acked = dfu->received;
    return reply(AKA_BLE_DFU_ACK, dfu->received);
}

void aka_ble_dfu_disconnected(aka_ble_dfu_t *dfu, uint32_t now_ms)
{
    dfu->told_idle = false;
    if (dfu->phase == AKA_BLE_DFU_RECEIVING) {
        dfu->progress_ms = now_ms;
        dfu->asked = AKA_BLE_DFU_NONE;
    }
}

bool aka_ble_dfu_tick(aka_ble_dfu_t *dfu, const aka_ble_dfu_port_t *port, uint32_t now_ms)
{
    if (dfu->phase != AKA_BLE_DFU_RECEIVING ||
        now_ms - dfu->progress_ms < AKA_BLE_DFU_TIMEOUT_MS) {
        return false;
    }
    aka_ble_dfu_reset(dfu, port);
    return true;
}

int aka_ble_dfu_percent(const aka_ble_dfu_t *dfu)
{
    if (dfu->phase == AKA_BLE_DFU_IDLE || dfu->start.size == 0) {
        return 0;
    }
    return (int)((uint64_t)dfu->received * 100 / dfu->start.size);
}
