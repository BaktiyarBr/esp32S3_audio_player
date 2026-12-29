// The firmware update protocol of docs/ble.md, without the radio and without
// flash: it collects the image in memory and says what to answer. Plain C,
// tested on the host. One task owns a transfer.
//
// The image is taken in order. A chunk that is missing or damaged is asked for
// again with the offset of the first byte that is not there yet, and the sender
// goes on from there. A transfer that makes no progress for 60 s, connected or
// not, is discarded.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_BLE_DFU_CHUNK_BYTES 240
#define AKA_BLE_DFU_DATA_HEADER_BYTES 6 // u32 offset, u16 CRC-16
#define AKA_BLE_DFU_PACKET_BYTES (AKA_BLE_DFU_DATA_HEADER_BYTES + AKA_BLE_DFU_CHUNK_BYTES)
#define AKA_BLE_DFU_SHA_BYTES 32
#define AKA_BLE_DFU_VERSION_BYTES 32
#define AKA_BLE_DFU_SIG_BYTES 124 // the whole .sig file of ticket 029
// op, u32 size, SHA-256, version, .sig
#define AKA_BLE_DFU_START_BYTES \
    (1 + 4 + AKA_BLE_DFU_SHA_BYTES + AKA_BLE_DFU_VERSION_BYTES + AKA_BLE_DFU_SIG_BYTES)
#define AKA_BLE_DFU_STATUS_BYTES 6
#define AKA_BLE_DFU_TIMEOUT_MS 60000
#define AKA_BLE_DFU_ACK_BYTES (16 * AKA_BLE_DFU_CHUNK_BYTES)

typedef enum {
    AKA_BLE_DFU_OP_START = 1,
    AKA_BLE_DFU_OP_ABORT = 2,
    AKA_BLE_DFU_OP_FINISH = 3,
} aka_ble_dfu_op_t;

typedef enum {
    AKA_BLE_DFU_NOTHING = 0, // nothing to send
    AKA_BLE_DFU_READY = 1,   // send from `offset`
    AKA_BLE_DFU_ACK = 2,     // `offset` bytes have arrived
    AKA_BLE_DFU_RESEND = 3,  // send again from `offset`
    AKA_BLE_DFU_INSTALLING = 4, // `code` is the percentage
    AKA_BLE_DFU_DONE = 5,    // installed, the player restarts
    AKA_BLE_DFU_ERROR = 6,   // `code` says why
    AKA_BLE_DFU_ABORTED = 7,
} aka_ble_dfu_type_t;

// The codes of AKA_BLE_DFU_ERROR (docs/ble.md, tools/ble_dfu.py).
typedef enum {
    AKA_BLE_DFU_OK = 0,
    AKA_BLE_DFU_BAD_COMMAND = 1,
    AKA_BLE_DFU_NOT_STARTED = 2,
    AKA_BLE_DFU_BUSY = 3,
    AKA_BLE_DFU_NO_MEMORY = 4,
    AKA_BLE_DFU_SIG_INVALID = 5,
    AKA_BLE_DFU_BOARD_MISMATCH = 6,
    AKA_BLE_DFU_NOT_NEWER = 7,
    AKA_BLE_DFU_SIZE_MISMATCH = 8,
    AKA_BLE_DFU_TOO_LARGE = 9,
    AKA_BLE_DFU_SHA_MISMATCH = 10,
    AKA_BLE_DFU_FLASH_ERROR = 11,
    AKA_BLE_DFU_UNCONFIRMED = 12,
    AKA_BLE_DFU_TIMED_OUT = 13,
    AKA_BLE_DFU_SIG_MISSING = 14,
    AKA_BLE_DFU_FAILED = 15,
} aka_ble_dfu_code_t;

typedef struct {
    uint8_t type;
    uint8_t code;
    uint32_t offset;
} aka_ble_dfu_status_t;

// What START announced.
typedef struct {
    uint32_t size;
    uint8_t sha256[AKA_BLE_DFU_SHA_BYTES];
    char version[AKA_BLE_DFU_VERSION_BYTES + 1];
    uint8_t sig[AKA_BLE_DFU_SIG_BYTES];
} aka_ble_dfu_start_t;

typedef struct {
    void *ctx;
    // Whether this image could be installed: AKA_BLE_DFU_OK, else why not.
    aka_ble_dfu_code_t (*accept)(void *ctx, const aka_ble_dfu_start_t *start);
    // Memory for the whole image, or NULL.
    uint8_t *(*alloc)(void *ctx, size_t bytes);
    void (*release)(void *ctx, uint8_t *image);
} aka_ble_dfu_port_t;

typedef enum {
    AKA_BLE_DFU_IDLE,
    AKA_BLE_DFU_RECEIVING,
    AKA_BLE_DFU_INSTALL, // the image is complete and belongs to the installer
} aka_ble_dfu_phase_t;

// A transfer. All zero is idle. Read the fields, change them only through the
// functions.
typedef struct {
    aka_ble_dfu_phase_t phase;
    aka_ble_dfu_start_t start;
    uint8_t *image;
    uint32_t received; // bytes in order from the start
    uint32_t acked;    // of the last ACK
    uint32_t asked;    // of the last RESEND, AKA_BLE_DFU_NONE before one
    uint32_t progress_ms;
    bool told_idle; // chunks without a transfer are answered once
} aka_ble_dfu_t;

#define AKA_BLE_DFU_NONE UINT32_MAX

// CRC-16/CCITT-FALSE, continuing from `crc` (start with 0xFFFF). A chunk's CRC
// covers its 4 offset bytes and its data.
uint16_t aka_ble_dfu_crc16(uint16_t crc, const uint8_t *data, size_t len);

void aka_ble_dfu_status_bytes(const aka_ble_dfu_status_t *status,
                              uint8_t out[AKA_BLE_DFU_STATUS_BYTES]);

// A write to the control point. `*install` says that the image is complete: the
// caller installs dfu->image and then calls aka_ble_dfu_installed().
aka_ble_dfu_status_t aka_ble_dfu_control(aka_ble_dfu_t *dfu, const aka_ble_dfu_port_t *port,
                                         const uint8_t *bytes, size_t len, uint32_t now_ms,
                                         bool *install);
// A write to the data characteristic.
aka_ble_dfu_status_t aka_ble_dfu_data(aka_ble_dfu_t *dfu, const uint8_t *bytes, size_t len,
                                      uint32_t now_ms);
// Starts the 60 s in which the same transfer can be resumed.
void aka_ble_dfu_disconnected(aka_ble_dfu_t *dfu, uint32_t now_ms);
// True if the transfer timed out just now; its memory is released.
bool aka_ble_dfu_tick(aka_ble_dfu_t *dfu, const aka_ble_dfu_port_t *port, uint32_t now_ms);
// Releases the image after an install, or whatever there is when the radio is
// turned off. Not while another task still reads the image.
void aka_ble_dfu_reset(aka_ble_dfu_t *dfu, const aka_ble_dfu_port_t *port);
// Of the image, 0 to 100.
int aka_ble_dfu_percent(const aka_ble_dfu_t *dfu);
