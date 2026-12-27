// The Bulk-Only Transport state machine and the SCSI commands. Plain C, tested
// on the host. The rules for a data stage that does not fit the command are the
// "13 cases" of the BOT specification, section 6.7.
#include <string.h>

#include "aka_msc_bot.h"

#define CBW_SIGNATURE 0x43425355u
#define CSW_SIGNATURE 0x53425355u
#define FLAG_TO_HOST 0x80u

#define STATUS_PASSED 0
#define STATUS_FAILED 1
#define STATUS_PHASE_ERROR 2

#define KEY_NOT_READY 0x02
#define KEY_MEDIUM_ERROR 0x03
#define KEY_ILLEGAL_REQUEST 0x05
#define CODE_NO_MEDIUM 0x3A
#define CODE_WRITE_ERROR 0x0C
#define CODE_READ_ERROR 0x11
#define CODE_BAD_COMMAND 0x20
#define CODE_BAD_ADDRESS 0x21
#define CODE_BAD_FIELD 0x24

#define SCSI_TEST_UNIT_READY 0x00
#define SCSI_REQUEST_SENSE 0x03
#define SCSI_INQUIRY 0x12
#define SCSI_MODE_SENSE_6 0x1A
#define SCSI_START_STOP_UNIT 0x1B
#define SCSI_PREVENT_ALLOW_REMOVAL 0x1E
#define SCSI_READ_FORMAT_CAPACITIES 0x23
#define SCSI_READ_CAPACITY_10 0x25
#define SCSI_READ_10 0x28
#define SCSI_WRITE_10 0x2A
#define SCSI_VERIFY_10 0x2F
#define SCSI_SYNCHRONIZE_CACHE_10 0x35
#define SCSI_MODE_SENSE_10 0x5A

#define SENSE_BYTES 18
#define INQUIRY_BYTES 36
#define VENDOR_AT 8
#define IDENTITY "aka     walkman SD      1.0 " // vendor, product, revision

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

static uint32_t be16(const uint8_t *p)
{
    return (uint32_t)p[0] << 8 | (uint32_t)p[1];
}

static void put_le32(uint8_t *p, uint32_t value)
{
    for (int i = 0; i < 4; i++) {
        p[i] = (uint8_t)(value >> (8 * i));
    }
}

static void put_be32(uint8_t *p, uint32_t value)
{
    for (int i = 0; i < 4; i++) {
        p[i] = (uint8_t)(value >> (8 * (3 - i)));
    }
}

static void set_sense(aka_msc_bot_t *bot, uint8_t key, uint8_t code)
{
    bot->sense_key = key;
    bot->sense_code = code;
    bot->sense_qualifier = 0;
}

static void await_command(aka_msc_bot_t *bot)
{
    bot->stage = AKA_MSC_COMMAND;
    // Not while a halted or busy endpoint: halt_cleared() comes back to it.
    if (bot->ops->out_idle(bot->ctx)) {
        bot->ops->receive(bot->ctx, bot->buffer, AKA_MSC_CBW_BYTES);
    }
}

static void send_status(aka_msc_bot_t *bot)
{
    put_le32(bot->buffer, CSW_SIGNATURE);
    put_le32(bot->buffer + 4, bot->tag);
    put_le32(bot->buffer + 8, bot->expected - bot->done + bot->lost);
    bot->buffer[12] = bot->status;
    bot->stage = AKA_MSC_STATUS_SENT;
    bot->ops->send(bot->ctx, bot->buffer, AKA_MSC_CSW_BYTES);
}

// The end of a command: halts what is left of the data stage, then the status.
static void finish(aka_msc_bot_t *bot)
{
    if (bot->done < bot->expected) {
        bot->ops->stall(bot->ctx, bot->to_host);
        if (bot->to_host) {
            bot->stage = AKA_MSC_STATUS_HELD;
            return;
        }
    }
    send_status(bot);
}

static void fail(aka_msc_bot_t *bot, uint8_t key, uint8_t code)
{
    set_sense(bot, key, code);
    bot->status = STATUS_FAILED;
    finish(bot);
}

static void phase_error(aka_msc_bot_t *bot)
{
    bot->status = STATUS_PHASE_ERROR;
    finish(bot);
}

// ---- commands that answer out of the buffer ----

// Sends the `length` bytes that are in the buffer, at most what was asked for.
static void answer(aka_msc_bot_t *bot, uint32_t length, uint32_t allocated)
{
    if (length > allocated) {
        length = allocated;
    }
    if (length > bot->expected) {
        length = bot->expected;
    }
    if (bot->expected > 0 && !bot->to_host) {
        phase_error(bot); // it wants to send data, not to get any
        return;
    }
    if (length == 0) {
        finish(bot);
        return;
    }
    bot->moving = 0;
    bot->left = 0;
    bot->stage = AKA_MSC_DATA_IN;
    bot->ops->send(bot->ctx, bot->buffer, length);
}

static bool medium(aka_msc_bot_t *bot)
{
    return !bot->ejected && bot->ops->present(bot->ctx);
}

static void request_sense(aka_msc_bot_t *bot, const uint8_t *cb)
{
    memset(bot->buffer, 0, SENSE_BYTES);
    bot->buffer[0] = 0x70; // current error, fixed format
    bot->buffer[2] = bot->sense_key;
    bot->buffer[7] = SENSE_BYTES - 8;
    bot->buffer[12] = bot->sense_code;
    bot->buffer[13] = bot->sense_qualifier;
    const uint32_t allocated = cb[4];
    set_sense(bot, 0, 0);
    answer(bot, SENSE_BYTES, allocated);
}

static void inquiry(aka_msc_bot_t *bot, const uint8_t *cb)
{
    const uint32_t allocated = be16(cb + 3);
    memset(bot->buffer, 0, INQUIRY_BYTES);
    bot->buffer[1] = 0x80; // removable
    bot->buffer[2] = 2;    // SPC version
    bot->buffer[3] = 2;    // response data format
    bot->buffer[4] = INQUIRY_BYTES - 5;
    memcpy(bot->buffer + VENDOR_AT, IDENTITY, sizeof(IDENTITY) - 1);
    answer(bot, INQUIRY_BYTES, allocated);
}

// Only "not write protected": there are no mode pages.
static void mode_sense_6(aka_msc_bot_t *bot, const uint8_t *cb)
{
    const uint32_t allocated = cb[4];
    memset(bot->buffer, 0, 4);
    bot->buffer[0] = 3;
    answer(bot, 4, allocated);
}

static void mode_sense_10(aka_msc_bot_t *bot, const uint8_t *cb)
{
    const uint32_t allocated = be16(cb + 7);
    memset(bot->buffer, 0, 8);
    bot->buffer[1] = 6;
    answer(bot, 8, allocated);
}

static void read_capacity(aka_msc_bot_t *bot)
{
    if (!medium(bot)) {
        fail(bot, KEY_NOT_READY, CODE_NO_MEDIUM);
        return;
    }
    put_be32(bot->buffer, bot->sectors - 1);
    put_be32(bot->buffer + 4, AKA_MSC_SECTOR);
    answer(bot, 8, 8);
}

static void read_format_capacities(aka_msc_bot_t *bot, const uint8_t *cb)
{
    const uint32_t allocated = be16(cb + 7);
    if (!medium(bot)) {
        fail(bot, KEY_NOT_READY, CODE_NO_MEDIUM);
        return;
    }
    memset(bot->buffer, 0, 4);
    bot->buffer[3] = 8; // one descriptor
    put_be32(bot->buffer + 4, bot->sectors);
    put_be32(bot->buffer + 8, AKA_MSC_SECTOR);
    bot->buffer[8] = 0x02; // formatted media, above the 24 bit block size
    answer(bot, 12, allocated);
}

static void start_stop(aka_msc_bot_t *bot, const uint8_t *cb)
{
    const bool load_eject = (cb[4] & 0x02) != 0;
    const bool start = (cb[4] & 0x01) != 0;
    if (load_eject && !start && !bot->ejected) {
        bot->ejected = true;
        bot->eject_pending = true;
    }
    answer(bot, 0, 0);
}

static void no_data(aka_msc_bot_t *bot)
{
    if (!medium(bot)) {
        fail(bot, KEY_NOT_READY, CODE_NO_MEDIUM);
        return;
    }
    answer(bot, 0, 0);
}

// ---- reading and writing ----

static void next_read(aka_msc_bot_t *bot)
{
    const uint32_t count = bot->left < bot->chunk ? bot->left : bot->chunk;
    if (!bot->ops->read(bot->ctx, bot->buffer, bot->lba, count)) {
        fail(bot, KEY_MEDIUM_ERROR, CODE_READ_ERROR);
        return;
    }
    bot->lba += count;
    bot->left -= count;
    bot->moving = count;
    bot->stage = AKA_MSC_DATA_IN;
    bot->ops->send(bot->ctx, bot->buffer, count * AKA_MSC_SECTOR);
}

static void next_write(aka_msc_bot_t *bot)
{
    bot->moving = bot->left < bot->chunk ? bot->left : bot->chunk;
    bot->stage = AKA_MSC_DATA_OUT;
    bot->ops->receive(bot->ctx, bot->buffer, bot->moving * AKA_MSC_SECTOR);
}

static void transfer(aka_msc_bot_t *bot, const uint8_t *cb, bool reading)
{
    const uint32_t lba = be32(cb + 2);
    const uint32_t count = be16(cb + 7);
    const uint32_t bytes = count * AKA_MSC_SECTOR;
    if (bot->expected == 0) {
        if (count == 0) {
            send_status(bot);
        } else {
            phase_error(bot);
        }
        return;
    }
    // A wrong direction or more than the computer takes; for a write also less.
    if (bot->to_host != reading || bytes > bot->expected || (!reading && bytes != bot->expected)) {
        phase_error(bot);
        return;
    }
    if (count == 0) {
        fail(bot, KEY_ILLEGAL_REQUEST, CODE_BAD_FIELD);
        return;
    }
    if (!medium(bot)) {
        fail(bot, KEY_NOT_READY, CODE_NO_MEDIUM);
        return;
    }
    if (lba >= bot->sectors || count > bot->sectors - lba) {
        fail(bot, KEY_ILLEGAL_REQUEST, CODE_BAD_ADDRESS);
        return;
    }
    bot->lba = lba;
    bot->left = count;
    if (reading) {
        next_read(bot);
    } else {
        next_write(bot);
    }
}

static void dispatch(aka_msc_bot_t *bot, const uint8_t *cb)
{
    switch (cb[0]) {
    case SCSI_READ_10: transfer(bot, cb, true); break;
    case SCSI_WRITE_10: transfer(bot, cb, false); break;
    case SCSI_TEST_UNIT_READY:
    case SCSI_SYNCHRONIZE_CACHE_10: // a write is on the card when it returns
    case SCSI_VERIFY_10: no_data(bot); break;
    case SCSI_REQUEST_SENSE: request_sense(bot, cb); break;
    case SCSI_INQUIRY: inquiry(bot, cb); break;
    case SCSI_MODE_SENSE_6: mode_sense_6(bot, cb); break;
    case SCSI_MODE_SENSE_10: mode_sense_10(bot, cb); break;
    case SCSI_READ_CAPACITY_10: read_capacity(bot); break;
    case SCSI_READ_FORMAT_CAPACITIES: read_format_capacities(bot, cb); break;
    case SCSI_START_STOP_UNIT: start_stop(bot, cb); break;
    case SCSI_PREVENT_ALLOW_REMOVAL: answer(bot, 0, 0); break;
    default: fail(bot, KEY_ILLEGAL_REQUEST, CODE_BAD_COMMAND); break;
    }
}

static void command(aka_msc_bot_t *bot, uint32_t bytes)
{
    if (bytes != AKA_MSC_CBW_BYTES || le32(bot->buffer) != CBW_SIGNATURE) {
        bot->stage = AKA_MSC_NEEDS_RESET;
        bot->ops->stall(bot->ctx, true);
        bot->ops->stall(bot->ctx, false);
        return;
    }
    // Copied: the buffer is used for the answer.
    uint8_t cb[16];
    memcpy(cb, bot->buffer + 15, sizeof(cb));
    bot->tag = le32(bot->buffer + 4);
    bot->expected = le32(bot->buffer + 8);
    bot->to_host = (bot->buffer[12] & FLAG_TO_HOST) != 0;
    bot->done = 0;
    bot->lost = 0;
    bot->left = 0;
    bot->status = STATUS_PASSED;
    dispatch(bot, cb);
}

static void sent(aka_msc_bot_t *bot, uint32_t bytes)
{
    bot->done += bytes;
    if (bot->left > 0) {
        next_read(bot);
    } else {
        finish(bot);
    }
}

static void received(aka_msc_bot_t *bot, uint32_t bytes)
{
    const uint32_t wanted = bot->moving * AKA_MSC_SECTOR;
    bot->done += bytes;
    if (bytes != wanted) {
        phase_error(bot); // the computer stopped short
        return;
    }
    if (!bot->ops->write(bot->ctx, bot->buffer, bot->lba, bot->moving)) {
        bot->lost = bytes; // counts as not processed
        fail(bot, KEY_MEDIUM_ERROR, CODE_WRITE_ERROR);
        return;
    }
    bot->lba += bot->moving;
    bot->left -= bot->moving;
    if (bot->left > 0) {
        next_write(bot);
    } else {
        send_status(bot);
    }
}

void aka_msc_bot_init(aka_msc_bot_t *bot, const aka_msc_bot_ops_t *ops, void *ctx,
                      uint8_t *buffer, uint32_t buffer_bytes, uint32_t sectors)
{
    *bot = (aka_msc_bot_t){.ops = ops,
                           .ctx = ctx,
                           .buffer = buffer,
                           .chunk = buffer_bytes / AKA_MSC_SECTOR,
                           .sectors = sectors};
}

void aka_msc_bot_open(aka_msc_bot_t *bot)
{
    set_sense(bot, 0, 0);
    await_command(bot);
}

void aka_msc_bot_done(aka_msc_bot_t *bot, bool in, uint32_t bytes)
{
    switch (bot->stage) {
    case AKA_MSC_COMMAND:
        if (!in) {
            command(bot, bytes);
        }
        break;
    case AKA_MSC_DATA_IN:
        if (in) {
            sent(bot, bytes);
        }
        break;
    case AKA_MSC_DATA_OUT:
        if (!in) {
            received(bot, bytes);
        }
        break;
    case AKA_MSC_STATUS_SENT:
        if (in) {
            if (bot->eject_pending) {
                bot->eject_pending = false;
                bot->ops->ejected(bot->ctx);
            }
            await_command(bot);
        }
        break;
    default:
        break;
    }
}

void aka_msc_bot_halt_cleared(aka_msc_bot_t *bot, bool in)
{
    if (bot->stage == AKA_MSC_NEEDS_RESET) {
        bot->ops->stall(bot->ctx, in); // only a reset helps
    } else if (in && bot->stage == AKA_MSC_STATUS_HELD) {
        send_status(bot);
    } else if (!in && bot->stage == AKA_MSC_COMMAND) {
        await_command(bot);
    }
}

void aka_msc_bot_reset(aka_msc_bot_t *bot)
{
    bot->stage = AKA_MSC_COMMAND;
    bot->eject_pending = false;
    set_sense(bot, 0, 0);
}
