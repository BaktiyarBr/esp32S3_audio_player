// USB mass storage, Bulk-Only Transport with the SCSI commands a computer needs
// for a removable card. No USB or SD calls of its own: the endpoints and the
// medium are behind aka_msc_bot_ops_t, so the host tests run this unchanged.
// Every call comes from one task (the USB device task).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_MSC_SECTOR 512u
#define AKA_MSC_CBW_BYTES 31u // command block wrapper
#define AKA_MSC_CSW_BYTES 13u // command status wrapper

typedef struct {
    // One transfer on an endpoint at a time; aka_msc_bot_done() tells its end.
    void (*receive)(void *ctx, uint8_t *data, uint32_t bytes); // bulk OUT
    void (*send)(void *ctx, uint8_t *data, uint32_t bytes);    // bulk IN
    void (*stall)(void *ctx, bool in);
    bool (*out_idle)(void *ctx); // OUT is neither busy nor halted
    // The card.
    bool (*present)(void *ctx);
    bool (*read)(void *ctx, uint8_t *data, uint32_t lba, uint32_t count);
    bool (*write)(void *ctx, const uint8_t *data, uint32_t lba, uint32_t count);
    // The computer ejected the drive, and has been told that it worked.
    void (*ejected)(void *ctx);
} aka_msc_bot_ops_t;

typedef enum {
    AKA_MSC_COMMAND,     // a CBW is awaited
    AKA_MSC_DATA_IN,     // to the computer
    AKA_MSC_DATA_OUT,    // from the computer
    AKA_MSC_STATUS_HELD, // IN is halted: the CSW follows when that is cleared
    AKA_MSC_STATUS_SENT,
    AKA_MSC_NEEDS_RESET, // a bad CBW: both halted until a reset
} aka_msc_stage_t;

typedef struct {
    const aka_msc_bot_ops_t *ops;
    void *ctx;
    uint8_t *buffer;      // for wrappers, answers and card data
    uint32_t chunk;       // sectors that fit into it
    uint32_t sectors;     // of the card
    aka_msc_stage_t stage;
    uint32_t tag;         // of the command under way
    uint32_t expected;    // bytes of its data stage, as the computer says
    uint32_t done;        // bytes moved over USB
    uint32_t lost;        // of those, received but not written
    bool to_host;         // direction of the data stage
    uint8_t status;       // for the CSW
    uint32_t lba;         // next sector
    uint32_t left;        // sectors still to move
    uint32_t moving;      // sectors of the transfer under way
    uint8_t sense_key;
    uint8_t sense_code;
    uint8_t sense_qualifier;
    bool eject_pending;   // tell after the CSW
    bool ejected;         // the drive has no medium any more
} aka_msc_bot_t;

// `buffer` holds at least one sector; only whole sectors of it are used.
void aka_msc_bot_init(aka_msc_bot_t *bot, const aka_msc_bot_ops_t *ops, void *ctx,
                      uint8_t *buffer, uint32_t buffer_bytes, uint32_t sectors);
// The computer configured the device: awaits the first command.
void aka_msc_bot_open(aka_msc_bot_t *bot);
// A transfer ended after `bytes`.
void aka_msc_bot_done(aka_msc_bot_t *bot, bool in, uint32_t bytes);
// The computer cleared the halt of an endpoint.
void aka_msc_bot_halt_cleared(aka_msc_bot_t *bot, bool in);
// The class request "Bulk-Only Mass Storage Reset".
void aka_msc_bot_reset(aka_msc_bot_t *bot);
