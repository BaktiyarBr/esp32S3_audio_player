// The transfers of aka_msc_bot.h on the two bulk endpoints as the controller
// gets them: divided (aka_msc_split.h), and followed through resets. No USB calls
// of its own, so the host tests run this unchanged.
//
// A Bulk-Only reset leaves a receive armed, maybe one for the second or third
// piece of a write. It stays armed, as the controller must not be given another
// on top of it, and the computer's next command arrives in it, after what the
// write had put there: from there it is moved to the start of the buffer, where
// the bot looks for it.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_msc_bot.h"
#include "aka_msc_split.h"

// Arms an endpoint with one piece. False: it did not.
typedef bool (*aka_msc_queue_t)(void *ctx, bool in, uint8_t *data, uint32_t bytes);

typedef struct {
    aka_msc_queue_t queue;
    void *ctx;
    aka_msc_bot_t *bot;
    uint8_t *buffer; // the bot's
    aka_msc_split_t split_in;
    aka_msc_split_t split_out;
    uint8_t *piece_out; // where the armed receive puts its bytes
    bool out_armed;
    bool out_abandoned; // by a reset: what arrives in it is a command
} aka_msc_pipe_t;

void aka_msc_pipe_init(aka_msc_pipe_t *pipe, aka_msc_queue_t queue, void *ctx, aka_msc_bot_t *bot,
                       uint8_t *buffer);

// For the bot's receive (in false) and send.
void aka_msc_pipe_queue(aka_msc_pipe_t *pipe, bool in, uint8_t *data, uint32_t bytes);

// The piece armed on an endpoint ended after `bytes`: the next is armed, or
// aka_msc_bot_done() is told.
void aka_msc_pipe_done(aka_msc_pipe_t *pipe, bool in, uint32_t bytes);

// A stall disarms its endpoint.
void aka_msc_pipe_stalled(aka_msc_pipe_t *pipe, bool in);

// A bus reset disarms both.
void aka_msc_pipe_bus_reset(aka_msc_pipe_t *pipe);

// A Bulk-Only reset: nothing follows the pieces that are armed.
void aka_msc_pipe_class_reset(aka_msc_pipe_t *pipe);

// True: a receive is armed, so the bot must not ask for another.
bool aka_msc_pipe_out_armed(const aka_msc_pipe_t *pipe);
