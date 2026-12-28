#include "aka_mp3_stream.h"

#include <inttypes.h>
#include <string.h>

#include "esp_log.h"

#define TAG "codec"
// How many headers must follow a frame found by searching.
#define CONFIRM_FRAMES 2
#define ID3V1_ID_BYTES 3

// Moves the unread bytes to the front and fills the rest of the window.
static esp_err_t refill(aka_mp3_stream_t *stream)
{
    stream->len -= stream->pos;
    memmove(stream->window, stream->window + stream->pos, stream->len);
    stream->pos = 0;
    size_t got = 0;
    const size_t want = sizeof(stream->window) - stream->len;
    esp_err_t err = aka_src_read_full(stream->src, stream->window + stream->len, want, &got);
    stream->len += got;
    stream->ended = got < want;
    return err;
}

esp_err_t aka_mp3_stream_open(aka_mp3_stream_t *stream, aka_src_t *src)
{
    *stream = (aka_mp3_stream_t){.src = src, .audio_start = src->tell(src)};
    for (;;) {
        uint8_t head[AKA_MP3_ID3V2_HEADER_BYTES];
        size_t got = 0;
        esp_err_t err = aka_src_read_full(src, head, sizeof(head), &got);
        if (err != ESP_OK) {
            return err;
        }
        const uint32_t tag = got == sizeof(head) ? aka_mp3_id3v2_bytes(head) : 0;
        if (tag == 0) {
            if (got > 0 && got < sizeof(head) && memcmp(head, "ID3", got < 3 ? got : 3) == 0) {
                return ESP_ERR_INVALID_SIZE; // cut inside a tag header
            }
            // Not a tag: these bytes are the start of the window.
            memcpy(stream->window, head, got);
            stream->len = got;
            return ESP_OK;
        }
        stream->audio_start += tag;
        err = aka_src_seek_to(src, stream->audio_start);
        if (err != ESP_OK) {
            return err;
        }
    }
}

esp_err_t aka_mp3_stream_rewind(aka_mp3_stream_t *stream)
{
    esp_err_t err = aka_src_seek_to(stream->src, stream->audio_start);
    if (err != ESP_OK) {
        return err;
    }
    stream->pos = 0;
    stream->len = 0;
    stream->ended = false;
    stream->synced = false;
    return ESP_OK;
}

// Whether a frame of this stream starts `at` bytes into the window.
static bool header_at(const aka_mp3_stream_t *stream, size_t at, const uint8_t *like,
                      aka_mp3_header_t *header)
{
    return at + AKA_MP3_HEADER_BYTES <= stream->len
           && aka_mp3_parse_header(stream->window + at, header)
           && (like == NULL || aka_mp3_same_stream(like, stream->window + at));
}

// Whether the frame at `at` is followed by what follows a real frame: more
// frames, the end of the stream or an ID3v1 tag. The window holds all of these
// unless the stream has ended.
static bool confirmed(const aka_mp3_stream_t *stream, size_t at, aka_mp3_header_t header)
{
    const uint8_t *first = stream->window + at;
    for (int i = 0; i < CONFIRM_FRAMES; i++) {
        at += header.frame_bytes;
        if (at + AKA_MP3_HEADER_BYTES > stream->len) {
            return true;
        }
        if (memcmp(stream->window + at, "TAG", ID3V1_ID_BYTES) == 0) {
            return true;
        }
        if (!header_at(stream, at, first, &header)) {
            return false;
        }
    }
    return true;
}

// Whether the bytes left at the end of the stream are the start of one more frame.
static bool cut_frame(const aka_mp3_stream_t *stream)
{
    const uint8_t *left = stream->window + stream->pos;
    const size_t count = stream->len - stream->pos;
    if (!stream->locked || !stream->synced || count == 0) {
        return false;
    }
    if (count < AKA_MP3_HEADER_BYTES) {
        return left[0] == stream->first[0] && (count == 1 || left[1] == stream->first[1]);
    }
    aka_mp3_header_t header;
    return aka_mp3_parse_header(left, &header) && aka_mp3_same_stream(stream->first, left)
           && header.frame_bytes > count;
}

// Whether a frame starts at window[pos], which holds a whole frame and more
// unless the stream has ended.
static bool frame_here(const aka_mp3_stream_t *stream, aka_mp3_header_t *header)
{
    const uint8_t *like = stream->locked ? stream->first : NULL;
    return header_at(stream, stream->pos, like, header)
           && stream->pos + header->frame_bytes <= stream->len
           && (stream->synced || confirmed(stream, stream->pos, *header));
}

esp_err_t aka_mp3_stream_next(aka_mp3_stream_t *stream, size_t skip_limit, const uint8_t **frame,
                              aka_mp3_header_t *header)
{
    // Enough to hold a frame and the headers that confirm it.
    const size_t need = (CONFIRM_FRAMES + 1) * AKA_MP3_FRAME_BYTES_MAX;
    size_t skipped = 0;
    *frame = NULL;
    for (;;) {
        if (!stream->ended && stream->len - stream->pos < need) {
            esp_err_t err = refill(stream);
            if (err != ESP_OK) {
                return err;
            }
            continue;
        }
        if (frame_here(stream, header)) {
            break;
        }
        if (stream->ended && cut_frame(stream)) {
            return ESP_ERR_INVALID_SIZE;
        }
        if (stream->pos >= stream->len) {
            return ESP_OK;
        }
        stream->synced = false;
        stream->pos++;
        if (++skipped > skip_limit) {
            return ESP_ERR_NOT_FOUND;
        }
    }
    if (skipped > 0 && stream->locked) {
        ESP_LOGW(TAG, "warn resync bytes=%u", (unsigned)skipped);
    }
    *frame = stream->window + stream->pos;
    if (!stream->locked) {
        memcpy(stream->first, *frame, AKA_MP3_HEADER_BYTES);
        stream->locked = true;
    }
    stream->synced = true;
    stream->pos += header->frame_bytes;
    return ESP_OK;
}
