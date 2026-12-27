// The Snapcast binary protocol (version 2), as far as a player needs it: the
// message header, what the server sends and the three things a client says.
// Plain C, tested on the host. See THIRD-PARTY-NOTICES.md for the reference.
//
// Every number is little endian. A message is a 26 byte header and `size`
// bytes of payload. Times are seconds and microseconds, here int64 us.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_SNAP_HEADER_BYTES 26
// A larger payload is a broken stream: 100 ms of 192 kHz stereo is 154 KB.
#define AKA_SNAP_PAYLOAD_MAX (256 * 1024)
#define AKA_SNAP_PORT_DEFAULT 1704
#define AKA_SNAP_CONTROL_PORT 1705

typedef enum {
    AKA_SNAP_CODEC_HEADER = 1,
    AKA_SNAP_WIRE_CHUNK = 2,
    AKA_SNAP_SERVER_SETTINGS = 3,
    AKA_SNAP_TIME = 4,
    AKA_SNAP_HELLO = 5,
    AKA_SNAP_STREAM_TAGS = 6,
    AKA_SNAP_CLIENT_INFO = 7,
} aka_snap_type_t;

typedef struct {
    uint16_t type;
    uint16_t id;
    uint16_t refers_to;
    int64_t sent_us;     // the sender's clock
    int64_t received_us; // the receiver's
    uint32_t size;       // of the payload
} aka_snap_header_t;

typedef struct {
    int32_t buffer_ms;  // from the time stamp of a chunk to when it is heard
    int32_t latency_ms; // of this client: it plays that much earlier
    int volume;         // 0..100
    bool muted;
} aka_snap_settings_t;

typedef struct {
    char codec[16]; // "pcm", "flac", "opus", ...; cut if longer
    const uint8_t *data;
    size_t len;
} aka_snap_codec_header_t;

typedef struct {
    int64_t stamp_us; // server clock, of the first frame
    const uint8_t *data;
    size_t len;
} aka_snap_chunk_t;

void aka_snap_header_read(const uint8_t bytes[AKA_SNAP_HEADER_BYTES], aka_snap_header_t *header);
void aka_snap_header_write(uint8_t bytes[AKA_SNAP_HEADER_BYTES], const aka_snap_header_t *header);

// The parsers take a whole payload. ESP_ERR_INVALID_SIZE: it is shorter than it
// says. ESP_ERR_INVALID_ARG: it says something impossible. What the returned
// pointers point to is part of `payload`.
esp_err_t aka_snap_parse_settings(const uint8_t *payload, size_t len, aka_snap_settings_t *out);
esp_err_t aka_snap_parse_codec_header(const uint8_t *payload, size_t len,
                                      aka_snap_codec_header_t *out);
esp_err_t aka_snap_parse_chunk(const uint8_t *payload, size_t len, aka_snap_chunk_t *out);
// The server's answer to a time request: its receive time minus our send time.
esp_err_t aka_snap_parse_time(const uint8_t *payload, size_t len, int64_t *latency_us);

// The builders write a whole message and return its length, 0 if it does not
// fit. `mac` is "xx:xx:xx:xx:xx:xx", also the client's id; it is not to be
// logged.
size_t aka_snap_build_hello(uint8_t *out, size_t size, const char *mac, const char *version,
                            int64_t now_us);
size_t aka_snap_build_time(uint8_t *out, size_t size, uint16_t id, int64_t now_us);
size_t aka_snap_build_client_info(uint8_t *out, size_t size, int volume, bool muted,
                                  int64_t now_us);

// The setting `snapcast_server`: "host" or "host:port", host being a name or an
// IPv4 address. "" (or '', as the console passes it on) means: find one, and
// gives an empty host. ESP_ERR_INVALID_ARG for anything else.
esp_err_t aka_snap_parse_server(const char *text, char *host, size_t size, uint16_t *port);
