// A transfer in pieces the USB controller can carry. The ESP32-S3's DWC2 counts
// the packets of one transfer in 7 bits, so it takes 127 packets of 64 bytes at
// most: a longer one wraps the counter, never ends, and after the computer gives
// up the controller's interrupt fires without end. TinyUSB does not divide it.
// No USB calls of its own, so the host tests run this unchanged.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_MSC_PIECE_MAX (127u * 64u)

// One per endpoint. All zeroes is "nothing under way".
typedef struct {
    uint8_t *next;   // where the piece after the one under way starts
    uint32_t left;   // bytes not yet asked for
    uint32_t moved;  // bytes of the pieces that have ended
    uint32_t asked;  // size of the piece under way
} aka_msc_split_t;

// Takes on `bytes` at `data` and returns the size of the first piece, which
// starts at `data`. What an earlier transfer left is forgotten.
uint32_t aka_msc_split_start(aka_msc_split_t *split, uint8_t *data, uint32_t bytes);

// The piece under way ended after `bytes`. True: queue another of *size bytes at
// *data. False: the transfer is over and *total bytes of it moved. A piece that
// ends short ends the transfer.
bool aka_msc_split_next(aka_msc_split_t *split, uint32_t bytes, uint8_t **data, uint32_t *size,
                        uint32_t *total);
