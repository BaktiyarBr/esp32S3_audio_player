// Vorbis headers packed by hand, for setups that no encoder writes.
#pragma once

#include <string.h>

#include "ogg_writer.h"

typedef struct {
    uint8_t data[256];
    size_t bits;
} packer_t;

// Vorbis packs from the least significant bit of each byte up.
static inline void pack(packer_t *packer, uint32_t value, unsigned bits)
{
    for (unsigned i = 0; i < bits; i++, packer->bits++) {
        packer->data[packer->bits / 8] |= (uint8_t)((value >> i & 1) << (packer->bits % 8));
    }
}

static inline void pack_text(packer_t *packer, const char *text)
{
    for (size_t i = 0; i < strlen(text); i++) {
        pack(packer, (uint8_t)text[i], 8);
    }
}

// A book of two one-bit code words, with one value each if it has `values`.
static inline void pack_book(packer_t *packer, unsigned dimensions, bool values)
{
    pack(packer, 0x564342, 24);
    pack(packer, dimensions, 16);
    pack(packer, 2, 24);             // entries
    pack(packer, 0, 2);              // not ordered, none left out
    pack(packer, 0, 10);             // two lengths of 1
    pack(packer, values ? 1 : 0, 4); // the kind of value table
    if (values) {
        pack(packer, 0, 32); // smallest
        pack(packer, 0, 32); // step
        pack(packer, 0, 4);  // one bit per value
        pack(packer, 0, 1);  // not a running sum
        // As many values as fit the entries: 2 for one dimension, else 1.
        pack(packer, 0, dimensions == 0 ? 0 : dimensions == 1 ? 2 : 1);
    }
}

// A mono setup with blocks of 8192 and one residue of type 0, whose partitions
// of `grouping` values are decoded with a book of `dimensions`.
static inline size_t vorbis_stream(uint8_t *into, unsigned dimensions, unsigned grouping)
{
    packer_t id = {0};
    pack(&id, 1, 8);
    pack_text(&id, "vorbis");
    pack(&id, 0, 32);    // version
    pack(&id, 1, 8);     // channels
    pack(&id, 44100, 32);
    pack(&id, 0, 32);
    pack(&id, 0, 32);
    pack(&id, 0, 32);
    pack(&id, 13, 4);
    pack(&id, 13, 4);
    pack(&id, 1, 1);

    packer_t setup = {0};
    pack(&setup, 5, 8);
    pack_text(&setup, "vorbis");
    pack(&setup, 1, 8); // two books
    pack_book(&setup, 1, false);
    pack_book(&setup, dimensions, true);
    pack(&setup, 0, 6);  // one time transform
    pack(&setup, 0, 16);
    pack(&setup, 0, 6); // one floor, of type 1 with no partitions
    pack(&setup, 1, 16);
    pack(&setup, 0, 5);
    pack(&setup, 0, 2);
    pack(&setup, 0, 4);
    pack(&setup, 0, 6); // one residue
    pack(&setup, 0, 16);
    pack(&setup, 0, 24);
    pack(&setup, 4096, 24);
    pack(&setup, grouping - 1, 24);
    pack(&setup, 0, 6); // one class
    pack(&setup, 0, 8); // the phrase book
    pack(&setup, 1, 3); // a book for the first pass
    pack(&setup, 0, 1);
    pack(&setup, 1, 8);
    pack(&setup, 0, 6); // one mapping
    pack(&setup, 0, 16);
    pack(&setup, 0, 4);
    pack(&setup, 0, 24);
    pack(&setup, 0, 6); // one mode
    pack(&setup, 1, 1);
    pack(&setup, 0, 32);
    pack(&setup, 0, 8);
    pack(&setup, 1, 1);

    static const uint8_t comment[] = {3, 'v', 'o', 'r', 'b', 'i', 's',
                                      0, 0,   0,   0,   0,   0,   0, 0, 1};
    static const uint8_t audio[] = {0};
    ogg_writer_t ogg = {.data = into, .serial = 3};
    ogg_packet_pages(&ogg, id.data, (id.bits + 7) / 8, OGG_BOS, 0);
    ogg_packet_pages(&ogg, comment, sizeof(comment), 0, 0);
    ogg_packet_pages(&ogg, setup.data, (setup.bits + 7) / 8, 0, 0);
    ogg_packet_pages(&ogg, audio, sizeof(audio), OGG_EOS, 0);
    return ogg.len;
}
