#include <stdio.h>
#include <string.h>

#include "aka_snap_json.h"
#include "aka_snap_proto.h"

#define US_PER_S 1000000
#define PROTOCOL_VERSION 2
#define VOLUME_MAX 100
// Beyond these a server's setting is nonsense and would break the timing.
#define BUFFER_MS_MAX 8000
#define LATENCY_MS_MAX 5000
#define HELLO_JSON_MAX 320
#define INFO_JSON_MAX 48

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void put32(uint8_t *p, uint32_t value)
{
    put16(p, (uint16_t)value);
    put16(p + 2, (uint16_t)(value >> 16));
}

// Seconds, then microseconds.
static int64_t get_time(const uint8_t *p)
{
    return (int64_t)(int32_t)get32(p) * US_PER_S + (int32_t)get32(p + 4);
}

static void put_time(uint8_t *p, int64_t us)
{
    put32(p, (uint32_t)(int32_t)(us / US_PER_S));
    put32(p + 4, (uint32_t)(int32_t)(us % US_PER_S));
}

void aka_snap_header_read(const uint8_t bytes[AKA_SNAP_HEADER_BYTES], aka_snap_header_t *header)
{
    *header = (aka_snap_header_t){
        .type = get16(bytes),
        .id = get16(bytes + 2),
        .refers_to = get16(bytes + 4),
        .sent_us = get_time(bytes + 6),
        .received_us = get_time(bytes + 14),
        .size = get32(bytes + 22),
    };
}

void aka_snap_header_write(uint8_t bytes[AKA_SNAP_HEADER_BYTES], const aka_snap_header_t *header)
{
    put16(bytes, header->type);
    put16(bytes + 2, header->id);
    put16(bytes + 4, header->refers_to);
    put_time(bytes + 6, header->sent_us);
    put_time(bytes + 14, header->received_us);
    put32(bytes + 22, header->size);
}

// A block that starts with its own length; `*next` is what follows it.
static esp_err_t take_block(const uint8_t *data, size_t len, const uint8_t **block,
                            size_t *block_len, size_t *next)
{
    if (len < 4) {
        return ESP_ERR_INVALID_SIZE;
    }
    const uint32_t size = get32(data);
    if (size > len - 4) {
        return ESP_ERR_INVALID_SIZE;
    }
    *block = data + 4;
    *block_len = size;
    *next = 4 + (size_t)size;
    return ESP_OK;
}

static long member_int(aka_json_t object, const char *key, long fallback)
{
    aka_json_t value;
    long number = 0;
    return aka_json_member(object, key, &value) && aka_json_int(value, &number) ? number : fallback;
}

static long clamp(long value, long min, long max)
{
    return value < min ? min : value > max ? max : value;
}

esp_err_t aka_snap_parse_settings(const uint8_t *payload, size_t len, aka_snap_settings_t *out)
{
    const uint8_t *text = NULL;
    size_t text_len = 0;
    size_t used = 0;
    const esp_err_t err = take_block(payload, len, &text, &text_len, &used);
    if (err != ESP_OK) {
        return err;
    }
    const aka_json_t json = {.at = (const char *)text, .end = (const char *)text + text_len};
    aka_json_t value;
    bool muted = false;
    long volume = 0;
    if (!aka_json_member(json, "volume", &value) || !aka_json_int(value, &volume)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (volume < 0 || volume > VOLUME_MAX) {
        return ESP_ERR_INVALID_ARG; // not clamped: a wrong one must not mean loud
    }
    if (aka_json_member(json, "muted", &value) && !aka_json_bool(value, &muted)) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = (aka_snap_settings_t){
        .buffer_ms = (int32_t)clamp(member_int(json, "bufferMs", 1000), 0, BUFFER_MS_MAX),
        .latency_ms = (int32_t)clamp(member_int(json, "latency", 0), -LATENCY_MS_MAX,
                                     LATENCY_MS_MAX),
        .volume = (int)volume,
        .muted = muted,
    };
    return ESP_OK;
}

esp_err_t aka_snap_parse_codec_header(const uint8_t *payload, size_t len,
                                      aka_snap_codec_header_t *out)
{
    const uint8_t *name = NULL;
    size_t name_len = 0;
    size_t used = 0;
    esp_err_t err = take_block(payload, len, &name, &name_len, &used);
    if (err != ESP_OK) {
        return err;
    }
    const uint8_t *data = NULL;
    size_t data_len = 0;
    size_t more = 0;
    err = take_block(payload + used, len - used, &data, &data_len, &more);
    if (err != ESP_OK) {
        return err;
    }
    *out = (aka_snap_codec_header_t){.data = data, .len = data_len};
    size_t i = 0;
    for (; i < name_len && i < sizeof(out->codec) - 1; i++) {
        // Printed in the log: nothing but letters and digits gets there.
        const char c = (char)name[i];
        const bool plain = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        out->codec[i] = plain ? c : '?';
    }
    out->codec[i] = '\0';
    return ESP_OK;
}

esp_err_t aka_snap_parse_chunk(const uint8_t *payload, size_t len, aka_snap_chunk_t *out)
{
    if (len < 8) {
        return ESP_ERR_INVALID_SIZE;
    }
    const uint8_t *data = NULL;
    size_t data_len = 0;
    size_t used = 0;
    const esp_err_t err = take_block(payload + 8, len - 8, &data, &data_len, &used);
    if (err != ESP_OK) {
        return err;
    }
    *out = (aka_snap_chunk_t){.stamp_us = get_time(payload), .data = data, .len = data_len};
    return ESP_OK;
}

esp_err_t aka_snap_parse_time(const uint8_t *payload, size_t len, int64_t *latency_us)
{
    if (len < 8) {
        return ESP_ERR_INVALID_SIZE;
    }
    *latency_us = get_time(payload);
    return ESP_OK;
}

// Header and payload of a message with `body_len` bytes; NULL if it won't fit.
static uint8_t *start_message(uint8_t *out, size_t size, uint16_t type, uint16_t id,
                              size_t body_len, int64_t now_us)
{
    if (size < AKA_SNAP_HEADER_BYTES || body_len > size - AKA_SNAP_HEADER_BYTES) {
        return NULL;
    }
    const aka_snap_header_t header = {
        .type = type, .id = id, .sent_us = now_us, .size = (uint32_t)body_len};
    aka_snap_header_write(out, &header);
    return out + AKA_SNAP_HEADER_BYTES;
}

// A message whose payload is a length and that much JSON.
static size_t json_message(uint8_t *out, size_t size, uint16_t type, const char *json,
                           size_t json_len, int64_t now_us)
{
    uint8_t *body = start_message(out, size, type, 0, 4 + json_len, now_us);
    if (body == NULL) {
        return 0;
    }
    put32(body, (uint32_t)json_len);
    memcpy(body + 4, json, json_len);
    return AKA_SNAP_HEADER_BYTES + 4 + json_len;
}

size_t aka_snap_build_hello(uint8_t *out, size_t size, const char *mac, const char *version,
                            int64_t now_us)
{
    char json[HELLO_JSON_MAX];
    const int len = snprintf(json, sizeof(json),
                             "{\"Arch\":\"xtensa\",\"ClientName\":\"aka_walkman\","
                             "\"HostName\":\"walkman\",\"ID\":\"%s\",\"Instance\":1,"
                             "\"MAC\":\"%s\",\"OS\":\"ESP-IDF\","
                             "\"SnapStreamProtocolVersion\":%d,\"Version\":\"%s\"}",
                             mac, mac, PROTOCOL_VERSION, version);
    if (len < 0 || (size_t)len >= sizeof(json)) {
        return 0;
    }
    return json_message(out, size, AKA_SNAP_HELLO, json, (size_t)len, now_us);
}

size_t aka_snap_build_time(uint8_t *out, size_t size, uint16_t id, int64_t now_us)
{
    uint8_t *body = start_message(out, size, AKA_SNAP_TIME, id, 8, now_us);
    if (body == NULL) {
        return 0;
    }
    memset(body, 0, 8);
    return AKA_SNAP_HEADER_BYTES + 8;
}

size_t aka_snap_build_client_info(uint8_t *out, size_t size, int volume, bool muted,
                                  int64_t now_us)
{
    char json[INFO_JSON_MAX];
    const int len = snprintf(json, sizeof(json), "{\"muted\":%s,\"volume\":%d}",
                             muted ? "true" : "false", volume);
    if (len < 0 || (size_t)len >= sizeof(json)) {
        return 0;
    }
    return json_message(out, size, AKA_SNAP_CLIENT_INFO, json, (size_t)len, now_us);
}

static bool host_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.'
           || c == '-' || c == '_';
}

esp_err_t aka_snap_parse_server(const char *text, char *host, size_t size, uint16_t *port)
{
    if (size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    host[0] = '\0';
    *port = AKA_SNAP_PORT_DEFAULT;
    if (strcmp(text, "''") == 0) {
        return ESP_OK;
    }
    size_t len = 0;
    while (host_char(text[len])) {
        len++;
    }
    if (len >= size || (len == 0 && text[0] != '\0')) {
        return ESP_ERR_INVALID_ARG;
    }
    if (text[len] == ':') {
        uint32_t number = 0;
        const char *digit = text + len + 1;
        for (; *digit >= '0' && *digit <= '9' && number <= UINT16_MAX; digit++) {
            number = number * 10 + (uint32_t)(*digit - '0');
        }
        if (*digit != '\0' || number == 0 || number > UINT16_MAX) {
            return ESP_ERR_INVALID_ARG;
        }
        *port = (uint16_t)number;
    } else if (text[len] != '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(host, text, len);
    host[len] = '\0';
    return ESP_OK;
}
