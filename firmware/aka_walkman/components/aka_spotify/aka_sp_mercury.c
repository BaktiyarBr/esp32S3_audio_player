#include <stdlib.h>
#include <string.h>

#include "aka_sp_mercury.h"
#include "aka_sp_mem.h"
#include "aka_sp_pb.h"

#define FLAG_PARTIAL 2
#define HEADER_MAX 512
#define GROWTH 4096

static void put_be16(uint8_t *out, size_t value)
{
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

static void clear(aka_sp_mercury_slot_t *slot)
{
    free(slot->data);
    *slot = (aka_sp_mercury_slot_t){0};
}

void aka_sp_mercury_reset(aka_sp_mercury_t *mercury)
{
    for (int i = 0; i < AKA_SP_MERCURY_PENDING; i++) {
        clear(&mercury->slots[i]);
    }
    mercury->clock = 0;
}

size_t aka_sp_mercury_request(uint8_t *out, size_t size, uint64_t sequence, const char *uri,
                              const char *method, const void *part, size_t part_len)
{
    // [2: 8][8: sequence][1: final][2: parts][2: header length]
    const size_t fixed = 15;
    if (size < fixed || part_len > UINT16_MAX) {
        return 0;
    }
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, out + fixed, size - fixed);
    aka_sp_pb_put_string(&w, 1, uri);
    aka_sp_pb_put_string(&w, 3, method);
    if (w.overflow || w.len > HEADER_MAX) {
        return 0;
    }
    const size_t parts = part != NULL ? 2 : 1;
    size_t len = fixed + w.len;
    put_be16(out, 8);
    for (int i = 0; i < 8; i++) {
        out[2 + i] = (uint8_t)(sequence >> (8 * (7 - i)));
    }
    out[10] = 1;
    put_be16(out + 11, parts);
    put_be16(out + 13, w.len);
    if (part != NULL) {
        if (size - len < 2 + part_len) {
            return 0;
        }
        put_be16(out + len, part_len);
        if (part_len > 0) {
            memcpy(out + len + 2, part, part_len);
        }
        len += 2 + part_len;
    }
    return len;
}

// The slot of a split message with that id, or a free one (the oldest if all are
// taken).
static aka_sp_mercury_slot_t *slot_for(aka_sp_mercury_t *mercury, const uint8_t *id,
                                       size_t id_len)
{
    aka_sp_mercury_slot_t *free_slot = NULL;
    aka_sp_mercury_slot_t *oldest = &mercury->slots[0];
    for (int i = 0; i < AKA_SP_MERCURY_PENDING; i++) {
        aka_sp_mercury_slot_t *slot = &mercury->slots[i];
        if (slot->used && slot->id_len == id_len && memcmp(slot->id, id, id_len) == 0) {
            return slot;
        }
        if (!slot->used && free_slot == NULL) {
            free_slot = slot;
        }
        if (slot->age < oldest->age) {
            oldest = slot;
        }
    }
    aka_sp_mercury_slot_t *slot = free_slot != NULL ? free_slot : oldest;
    clear(slot);
    slot->used = true;
    slot->id_len = id_len;
    memcpy(slot->id, id, id_len);
    slot->age = ++mercury->clock;
    return slot;
}

static bool append(aka_sp_mercury_slot_t *slot, const uint8_t *data, size_t len, bool continues)
{
    if (!continues) {
        if (slot->count > AKA_SP_MERCURY_PARTS) {
            return false;
        }
        slot->count++;
    }
    if (len > AKA_SP_MERCURY_MAX - slot->len) {
        return false;
    }
    if (slot->len + len > slot->size) {
        const size_t size = (slot->len + len + GROWTH - 1) / GROWTH * GROWTH;
        uint8_t *grown = aka_sp_realloc(slot->data, size);
        if (grown == NULL) {
            return false;
        }
        slot->data = grown;
        slot->size = size;
    }
    if (len > 0) {
        memcpy(slot->data + slot->len, data, len);
        slot->len += len;
    }
    slot->ends[slot->count - 1] = slot->len;
    return true;
}

static bool deliver(const aka_sp_mercury_slot_t *slot, aka_sp_mercury_message_t *message)
{
    if (slot->count == 0) {
        return false;
    }
    *message = (aka_sp_mercury_message_t){0};
    for (size_t i = 0; i < slot->id_len; i++) {
        message->sequence = (message->sequence << 8) | slot->id[i];
    }
    const uint8_t *header = slot->data;
    const size_t header_len = slot->ends[0];
    aka_sp_pb_field_t field;
    if (aka_sp_pb_find(header, header_len, 1, &field)) {
        aka_sp_pb_text(&field, message->uri, sizeof(message->uri));
    }
    const uint64_t status = aka_sp_pb_find_uint(header, header_len, 4, 0);
    message->status = aka_sp_pb_sint32(status);
    message->parts = slot->count - 1;
    for (unsigned i = 0; i < message->parts; i++) {
        message->part[i] = slot->data + slot->ends[i];
        message->part_len[i] = slot->ends[i + 1] - slot->ends[i];
    }
    return true;
}

bool aka_sp_mercury_take(aka_sp_mercury_t *mercury, const uint8_t *data, size_t len,
                         aka_sp_mercury_message_t *message)
{
    // A message that was handed out last time is let go of now.
    for (int i = 0; i < AKA_SP_MERCURY_PENDING; i++) {
        aka_sp_mercury_slot_t *slot = &mercury->slots[i];
        if (slot->used && slot->age == 0) {
            clear(slot);
        }
    }
    if (len < 5) {
        return false;
    }
    const size_t id_len = (size_t)data[0] << 8 | data[1];
    if (id_len == 0 || id_len > 8 || len < 2 + id_len + 3) {
        return false;
    }
    const uint8_t *id = data + 2;
    size_t at = 2 + id_len;
    const uint8_t flags = data[at];
    const unsigned count = (unsigned)data[at + 1] << 8 | data[at + 2];
    at += 3;
    aka_sp_mercury_slot_t *slot = slot_for(mercury, id, id_len);
    for (unsigned i = 0; i < count; i++) {
        if (len - at < 2) {
            clear(slot);
            return false;
        }
        const size_t part = (size_t)data[at] << 8 | data[at + 1];
        at += 2;
        const bool continues = i == 0 && slot->open;
        if (part > len - at || !append(slot, data + at, part, continues)) {
            clear(slot);
            return false;
        }
        at += part;
    }
    if (flags == FLAG_PARTIAL) {
        slot->open = count > 0;
        return false;
    }
    slot->open = false;
    if (!deliver(slot, message)) {
        clear(slot);
        return false;
    }
    slot->age = 0; // to be let go of
    return true;
}
