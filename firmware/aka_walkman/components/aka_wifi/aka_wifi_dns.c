// The name server of the access point: every name is the player, so that a
// phone finds the portal. Plain C, tested on the host.
#include <string.h>

#include "aka_wifi_portal.h"

#define HEADER_BYTES 12
#define QUESTION_TAIL_BYTES 4 // type and class
#define ANSWER_BYTES 16
#define TYPE_A 1
#define CLASS_IN 1
#define TTL_SECONDS 60

// The end of the question's name, or 0 for one that does not end.
static size_t name_end(const uint8_t *query, size_t length)
{
    size_t at = HEADER_BYTES;
    while (at < length && query[at] != 0) {
        if (query[at] > 63) {
            return 0; // a question has no pointers
        }
        at += (size_t)query[at] + 1;
    }
    return at < length ? at + 1 : 0;
}

static void put16(uint8_t *at, unsigned value)
{
    at[0] = (uint8_t)(value >> 8);
    at[1] = (uint8_t)value;
}

size_t aka_wifi_dns_reply(const uint8_t *query, size_t length, uint32_t ip4, uint8_t *reply,
                          size_t size)
{
    // A standard query with one question.
    if (length < HEADER_BYTES || (query[2] & 0xf8) != 0 || query[4] != 0 || query[5] != 1) {
        return 0;
    }
    const size_t tail = name_end(query, length);
    if (tail == 0 || tail + QUESTION_TAIL_BYTES > length) {
        return 0;
    }
    const size_t question = tail + QUESTION_TAIL_BYTES;
    // Only an IPv4 address is given; other questions get an empty answer.
    const bool address = query[tail] == 0 && query[tail + 1] == TYPE_A && query[tail + 2] == 0
                         && query[tail + 3] == CLASS_IN;
    const size_t total = question + (address ? ANSWER_BYTES : 0);
    if (total > size) {
        return 0;
    }
    memcpy(reply, query, question); // what followed the question is dropped
    reply[2] = (uint8_t)(0x84 | (query[2] & 0x01)); // answer, authoritative
    reply[3] = 0;
    put16(reply + 6, address ? 1 : 0);
    put16(reply + 8, 0);
    put16(reply + 10, 0);
    if (address) {
        uint8_t *answer = reply + question;
        put16(answer, 0xc000 | HEADER_BYTES); // the name of the question
        put16(answer + 2, TYPE_A);
        put16(answer + 4, CLASS_IN);
        put16(answer + 6, 0);
        put16(answer + 8, TTL_SECONDS);
        put16(answer + 10, 4);
        memcpy(answer + 12, &ip4, 4); // already in network byte order
    }
    return total;
}
