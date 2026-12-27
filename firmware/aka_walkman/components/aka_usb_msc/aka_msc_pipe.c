#include <string.h>

#include "aka_msc_pipe.h"

#define PACKET_BYTES 64u
void aka_msc_pipe_init(aka_msc_pipe_t *pipe, aka_msc_queue_t queue, void *ctx,
                       aka_msc_bot_t *bot, uint8_t *buffer)
{
    *pipe = (aka_msc_pipe_t){.queue = queue, .ctx = ctx, .bot = bot, .buffer = buffer};
}

static void arm(aka_msc_pipe_t *pipe, bool in, uint8_t *data, uint32_t bytes)
{
    const bool armed = pipe->queue(pipe->ctx, in, data, bytes);
    if (!in) {
        pipe->piece_out = data;
        pipe->out_armed = armed;
        pipe->out_abandoned = false;
    }
}

void aka_msc_pipe_queue(aka_msc_pipe_t *pipe, bool in, uint8_t *data, uint32_t bytes)
{
    aka_msc_split_t *split = in ? &pipe->split_in : &pipe->split_out;
    arm(pipe, in, data, aka_msc_split_start(split, data, bytes));
}

// What the bot is told of a receive that ended. In one that a reset abandoned,
// the next command is the short packet that ended it, after whatever the given
// up write had already put there: it is moved to the start of the buffer.
// Anything else is passed on as it is, and is not a command.
static uint32_t received(aka_msc_pipe_t *pipe, uint32_t bytes)
{
    pipe->out_armed = false;
    if (!pipe->out_abandoned) {
        return bytes;
    }
    pipe->out_abandoned = false;
    if (bytes > AKA_MSC_PIECE_MAX || bytes % PACKET_BYTES != AKA_MSC_CBW_BYTES) {
        return bytes;
    }
    memmove(pipe->buffer, pipe->piece_out + bytes - AKA_MSC_CBW_BYTES, AKA_MSC_CBW_BYTES);
    return AKA_MSC_CBW_BYTES;
}

void aka_msc_pipe_done(aka_msc_pipe_t *pipe, bool in, uint32_t bytes)
{
    uint8_t *data = NULL;
    uint32_t size = 0;
    uint32_t total = 0;
    if (!in) {
        bytes = received(pipe, bytes);
    }
    if (aka_msc_split_next(in ? &pipe->split_in : &pipe->split_out, bytes, &data, &size, &total)) {
        arm(pipe, in, data, size);
    } else {
        aka_msc_bot_done(pipe->bot, in, total);
    }
}

void aka_msc_pipe_stalled(aka_msc_pipe_t *pipe, bool in)
{
    if (in) {
        pipe->split_in = (aka_msc_split_t){0};
        return;
    }
    pipe->split_out = (aka_msc_split_t){0};
    pipe->out_armed = false;
    pipe->out_abandoned = false;
}

void aka_msc_pipe_bus_reset(aka_msc_pipe_t *pipe)
{
    aka_msc_pipe_stalled(pipe, true);
    aka_msc_pipe_stalled(pipe, false);
}

void aka_msc_pipe_class_reset(aka_msc_pipe_t *pipe)
{
    pipe->split_in = (aka_msc_split_t){0};
    pipe->split_out = (aka_msc_split_t){0};
    pipe->out_abandoned = pipe->out_armed;
}

bool aka_msc_pipe_out_armed(const aka_msc_pipe_t *pipe)
{
    return pipe->out_armed;
}
