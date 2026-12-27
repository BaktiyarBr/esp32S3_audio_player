#include <string.h>

#include "aka_sp_pb.h"

#define VARINT_BYTES_MAX 10
#define FIELD_NUMBER_MAX 0x1fffffffu

void aka_sp_pb_open(aka_sp_pb_reader_t *reader, const void *data, size_t len)
{
    const uint8_t *at = data;
    *reader = (aka_sp_pb_reader_t){.at = at, .end = at != NULL ? at + len : at};
}

static bool fail(aka_sp_pb_reader_t *reader)
{
    reader->bad = true;
    return false;
}

static bool read_varint(aka_sp_pb_reader_t *reader, uint64_t *out)
{
    uint64_t value = 0;
    for (int i = 0; i < VARINT_BYTES_MAX; i++) {
        if (reader->at >= reader->end) {
            return fail(reader);
        }
        const uint8_t byte = *reader->at++;
        value |= (uint64_t)(byte & 0x7f) << (7 * i);
        if ((byte & 0x80) == 0) {
            *out = value;
            return true;
        }
    }
    return fail(reader);
}

static bool skip(aka_sp_pb_reader_t *reader, size_t len)
{
    if ((size_t)(reader->end - reader->at) < len) {
        return fail(reader);
    }
    reader->at += len;
    return true;
}

bool aka_sp_pb_next(aka_sp_pb_reader_t *reader, aka_sp_pb_field_t *field)
{
    *field = (aka_sp_pb_field_t){0};
    if (reader->bad || reader->at >= reader->end) {
        return false;
    }
    uint64_t key = 0;
    if (!read_varint(reader, &key)) {
        return false;
    }
    const uint64_t number = key >> 3;
    if (number == 0 || number > FIELD_NUMBER_MAX) {
        return fail(reader);
    }
    field->number = (uint32_t)number;
    field->type = (aka_sp_pb_type_t)(key & 7u);
    uint64_t len = 0;
    switch (field->type) {
    case AKA_SP_PB_VARINT: return read_varint(reader, &field->value);
    case AKA_SP_PB_FIXED64: return skip(reader, 8);
    case AKA_SP_PB_FIXED32: return skip(reader, 4);
    case AKA_SP_PB_BYTES:
        if (!read_varint(reader, &len)) {
            return false;
        }
        if (len > (uint64_t)(reader->end - reader->at)) {
            return fail(reader);
        }
        field->data = reader->at;
        field->len = (size_t)len;
        reader->at += field->len;
        return true;
    default: return fail(reader); // groups are not used
    }
}

bool aka_sp_pb_find(const void *data, size_t len, uint32_t number, aka_sp_pb_field_t *field)
{
    aka_sp_pb_reader_t reader;
    aka_sp_pb_open(&reader, data, len);
    while (aka_sp_pb_next(&reader, field)) {
        if (field->number == number && field->type == AKA_SP_PB_BYTES) {
            return true;
        }
    }
    *field = (aka_sp_pb_field_t){0};
    return false;
}

uint64_t aka_sp_pb_find_uint(const void *data, size_t len, uint32_t number, uint64_t fallback)
{
    aka_sp_pb_reader_t reader;
    aka_sp_pb_field_t field;
    aka_sp_pb_open(&reader, data, len);
    while (aka_sp_pb_next(&reader, &field)) {
        if (field.number == number && field.type == AKA_SP_PB_VARINT) {
            return field.value;
        }
    }
    return fallback;
}

void aka_sp_pb_text(const aka_sp_pb_field_t *field, char *out, size_t size)
{
    size_t len = field->data != NULL ? field->len : 0;
    len = len < size ? len : size - 1;
    // Not in the middle of a UTF-8 character.
    while (len > 0 && len < field->len && (field->data[len] & 0xc0) == 0x80) {
        len--;
    }
    if (len > 0) {
        memcpy(out, field->data, len);
    }
    out[len] = '\0';
}

int32_t aka_sp_pb_sint32(uint64_t value)
{
    const uint32_t v = (uint32_t)value;
    return (int32_t)(v >> 1) ^ -(int32_t)(v & 1u);
}

void aka_sp_pb_start(aka_sp_pb_writer_t *writer, void *buffer, size_t size)
{
    *writer = (aka_sp_pb_writer_t){.data = buffer, .size = size};
}

static void put_raw(aka_sp_pb_writer_t *writer, const void *data, size_t len)
{
    if (writer->overflow || writer->size - writer->len < len) {
        writer->overflow = true;
        return;
    }
    if (len > 0) {
        memcpy(writer->data + writer->len, data, len);
        writer->len += len;
    }
}

static size_t encode_varint(uint64_t value, uint8_t out[VARINT_BYTES_MAX])
{
    size_t len = 0;
    do {
        out[len] = (uint8_t)(value & 0x7f);
        value >>= 7;
        out[len] |= value != 0 ? 0x80 : 0;
        len++;
    } while (value != 0);
    return len;
}

static void put_varint(aka_sp_pb_writer_t *writer, uint64_t value)
{
    uint8_t bytes[VARINT_BYTES_MAX];
    put_raw(writer, bytes, encode_varint(value, bytes));
}

static void put_key(aka_sp_pb_writer_t *writer, uint32_t number, aka_sp_pb_type_t type)
{
    put_varint(writer, ((uint64_t)number << 3) | (uint64_t)type);
}

void aka_sp_pb_put_uint(aka_sp_pb_writer_t *writer, uint32_t number, uint64_t value)
{
    put_key(writer, number, AKA_SP_PB_VARINT);
    put_varint(writer, value);
}

void aka_sp_pb_put_bytes(aka_sp_pb_writer_t *writer, uint32_t number, const void *data,
                         size_t len)
{
    put_key(writer, number, AKA_SP_PB_BYTES);
    put_varint(writer, len);
    put_raw(writer, data, len);
}

void aka_sp_pb_put_string(aka_sp_pb_writer_t *writer, uint32_t number, const char *text)
{
    aka_sp_pb_put_bytes(writer, number, text, strlen(text));
}

size_t aka_sp_pb_open_message(aka_sp_pb_writer_t *writer, uint32_t number)
{
    put_key(writer, number, AKA_SP_PB_BYTES);
    return writer->len;
}

void aka_sp_pb_close_message(aka_sp_pb_writer_t *writer, size_t mark)
{
    if (writer->overflow) {
        return;
    }
    // The length goes in front of the body, which moves up to make room.
    const size_t body = writer->len - mark;
    uint8_t bytes[VARINT_BYTES_MAX];
    const size_t n = encode_varint(body, bytes);
    if (writer->size - writer->len < n) {
        writer->overflow = true;
        return;
    }
    memmove(writer->data + mark + n, writer->data + mark, body);
    memcpy(writer->data + mark, bytes, n);
    writer->len += n;
}
