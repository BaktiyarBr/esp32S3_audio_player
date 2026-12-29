// Mercury, the request and publish messages inside the access point connection:
// building a request, and putting a reply or an event together from one or more
// packets. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_SP_MERCURY_URI_MAX 192    // with the terminator
#define AKA_SP_MERCURY_PARTS 4        // behind the header
#define AKA_SP_MERCURY_PENDING 3      // messages that are split at the same time
#define AKA_SP_MERCURY_MAX (320 * 1024)

typedef struct {
    bool used;
    uint8_t id[8];
    size_t id_len;
    uint8_t *data; // the parts, one behind the other
    size_t len;
    size_t size;
    size_t ends[AKA_SP_MERCURY_PARTS + 1]; // of the header and each part
    unsigned count;
    bool open; // the last part goes on in the next packet
    uint32_t age;
} aka_sp_mercury_slot_t;

typedef struct {
    aka_sp_mercury_slot_t slots[AKA_SP_MERCURY_PENDING];
    uint32_t clock;
} aka_sp_mercury_t;

typedef struct {
    uint64_t sequence; // of our request; 0 for an event
    char uri[AKA_SP_MERCURY_URI_MAX];
    int status; // 0 if the header has none
    unsigned parts;
    const uint8_t *part[AKA_SP_MERCURY_PARTS];
    size_t part_len[AKA_SP_MERCURY_PARTS];
} aka_sp_mercury_message_t;

// Frees what is pending; the structure can be used again.
void aka_sp_mercury_reset(aka_sp_mercury_t *mercury);

// The payload of a request packet, with one part or none (`part` NULL). Returns
// its length, 0 if it does not fit.
size_t aka_sp_mercury_request(uint8_t *out, size_t size, uint64_t sequence, const char *uri,
                              const char *method, const void *part, size_t part_len);

// Takes the payload of a packet. true: *message is complete and stays valid
// until the next call. Damaged and oversized messages are dropped.
bool aka_sp_mercury_take(aka_sp_mercury_t *mercury, const uint8_t *data, size_t len,
                         aka_sp_mercury_message_t *message);
