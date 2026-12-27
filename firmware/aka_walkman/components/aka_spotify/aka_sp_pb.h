// As much of Protocol Buffers as the Spotify messages need, read and written by
// hand. Everything that is read comes from the network: a length that points
// past the message makes it bad, and nothing is allocated. Plain C, tested on
// the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    AKA_SP_PB_VARINT = 0,
    AKA_SP_PB_FIXED64 = 1,
    AKA_SP_PB_BYTES = 2,
    AKA_SP_PB_FIXED32 = 5,
} aka_sp_pb_type_t;

typedef struct {
    const uint8_t *at;
    const uint8_t *end;
    bool bad;
} aka_sp_pb_reader_t;

typedef struct {
    uint32_t number;
    aka_sp_pb_type_t type;
    uint64_t value;      // of a varint, else 0
    const uint8_t *data; // of a length-delimited field, else NULL
    size_t len;          // likewise
} aka_sp_pb_field_t;

void aka_sp_pb_open(aka_sp_pb_reader_t *reader, const void *data, size_t len);
// The next field. false at the end, or if the message is damaged (reader->bad).
bool aka_sp_pb_next(aka_sp_pb_reader_t *reader, aka_sp_pb_field_t *field);
// The first length-delimited field of that number; false if there is none or
// the message is damaged.
bool aka_sp_pb_find(const void *data, size_t len, uint32_t number, aka_sp_pb_field_t *field);
// The first varint field of that number, else `fallback`.
uint64_t aka_sp_pb_find_uint(const void *data, size_t len, uint32_t number, uint64_t fallback);
// A bytes field as text, cut to fit; bytes after a NUL are dropped.
void aka_sp_pb_text(const aka_sp_pb_field_t *field, char *out, size_t size);
int32_t aka_sp_pb_sint32(uint64_t value);

typedef struct {
    uint8_t *data;
    size_t size;
    size_t len;
    bool overflow; // something did not fit: the message is of no use
} aka_sp_pb_writer_t;

void aka_sp_pb_start(aka_sp_pb_writer_t *writer, void *buffer, size_t size);
void aka_sp_pb_put_uint(aka_sp_pb_writer_t *writer, uint32_t number, uint64_t value);
void aka_sp_pb_put_bytes(aka_sp_pb_writer_t *writer, uint32_t number, const void *data,
                         size_t len);
void aka_sp_pb_put_string(aka_sp_pb_writer_t *writer, uint32_t number, const char *text);
// A nested message: what is written between the two belongs to it.
size_t aka_sp_pb_open_message(aka_sp_pb_writer_t *writer, uint32_t number);
void aka_sp_pb_close_message(aka_sp_pb_writer_t *writer, size_t mark);
