#include "aka_msc_split.h"

static uint32_t take(aka_msc_split_t *split)
{
    const uint32_t size = split->left < AKA_MSC_PIECE_MAX ? split->left : AKA_MSC_PIECE_MAX;
    split->asked = size;
    split->left -= size;
    split->next += size;
    return size;
}

uint32_t aka_msc_split_start(aka_msc_split_t *split, uint8_t *data, uint32_t bytes)
{
    *split = (aka_msc_split_t){.next = data, .left = bytes};
    return take(split);
}

bool aka_msc_split_next(aka_msc_split_t *split, uint32_t bytes, uint8_t **data, uint32_t *size,
                        uint32_t *total)
{
    split->moved += bytes;
    if (split->left > 0 && bytes == split->asked) {
        *data = split->next;
        *size = take(split);
        return true;
    }
    *total = split->moved;
    *split = (aka_msc_split_t){0};
    return false;
}
