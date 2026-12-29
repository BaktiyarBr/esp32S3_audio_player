// A FLAC stream that is joined while it runs, as MPD's is after a pause or a
// skip: the header, then frames numbered from where the server is. The player's
// decoder wants them in sequence from 0, so this source numbers them again. A
// frame whose checksum is wrong is left out; a stream with no good frame left
// fails, so that no damage keeps the player busy. Plain C, tested on the host.
#include <stddef.h>
#include <string.h>

#include "aka_mpd_core.h"
#include "aka_mpd_flac.h"

#define FRAME_BYTES_MAX (64 * 1024) // one frame and the header that ends it
#define HEADROOM 8                  // a longer number moves the header back
#define HEADER_BYTES_MAX 16
#define NUMBER_BYTES_MAX 7
#define CRC16_BYTES 2
#define READ_BYTES 1024
#define BLOCK_HEAD_BYTES 4
#define MAGIC_BYTES 4
#define LAST_BLOCK 0x80
#define CHANNELS_MAX 8
#define SUBFRAME_SPARE_BYTES 16
// Without a good frame in between: each damaged start costs a pass over the
// buffer, and more bytes than these are no FLAC stream.
#define RESYNCS_MAX 16
#define LOST_BYTES_MAX (256 * 1024)

typedef struct {
    size_t bytes; // of the header, with its checksum
    size_t number_bytes;
    uint32_t samples;
    size_t bound; // the most such a frame can take, all samples verbatim
    bool by_sample; // numbered by its first sample, not by its place
} header_t;

typedef struct {
    aka_src_t base;
    aka_src_t *inner;
    uint64_t given;  // bytes handed out
    uint64_t number; // of the next frame
    // The header of the stream, passed on as it is.
    size_t meta_left;
    bool meta_done; // the block in hand is the last
    bool in_frames;
    uint8_t block_head[BLOCK_HEAD_BYTES];
    // What has been read and not handed out, at data + HEADROOM.
    size_t len;
    size_t scan; // where the end of the frame is looked for
    size_t summed;
    uint16_t sum; // of the first `summed` bytes
    size_t used;  // input that the frame being given came from
    unsigned resyncs; // damaged starts since the last good frame
    size_t lost;      // bytes dropped since then
    const uint8_t *out;
    size_t out_len;
    uint8_t data[HEADROOM + FRAME_BYTES_MAX];
} flac_t;

static uint8_t crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (uint8_t)(crc & 0x80 ? (crc << 1) ^ 0x07 : crc << 1);
        }
    }
    return crc;
}

static uint16_t crc16_add(uint16_t crc, uint8_t byte)
{
    static const uint16_t NIBBLE[16] = {0x0000, 0x8005, 0x800f, 0x000a, 0x801b, 0x001e,
                                        0x0014, 0x8011, 0x8033, 0x0036, 0x003c, 0x8039,
                                        0x0028, 0x802d, 0x8027, 0x0022};
    crc = (uint16_t)((crc << 4) ^ NIBBLE[((crc >> 12) ^ (byte >> 4)) & 0x0f]);
    return (uint16_t)((crc << 4) ^ NIBBLE[((crc >> 12) ^ byte) & 0x0f]);
}

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

// The length of the coded number that begins with `first`, or 0.
static size_t number_length(uint8_t first)
{
    size_t ones = 0;
    while (ones < 8 && (first & (0x80 >> ones))) {
        ones++;
    }
    if (ones == 0) {
        return 1;
    }
    return ones == 1 || ones > NUMBER_BYTES_MAX ? 0 : ones;
}

static uint32_t block_samples(unsigned code, const uint8_t *extra)
{
    if (code == 1) {
        return 192;
    }
    if (code <= 5) {
        return 576u << (code - 2);
    }
    if (code <= 7) {
        return (code == 6 ? extra[0] : be16(extra)) + 1u;
    }
    return 256u << (code - 8);
}

static size_t frame_bound(unsigned channel_code, unsigned bits_code, uint32_t samples)
{
    static const uint8_t BITS[8] = {32, 8, 12, 32, 16, 20, 24, 32}; // 32: not said
    const size_t channels = channel_code < CHANNELS_MAX ? channel_code + 1 : 2;
    const size_t bits = BITS[bits_code] + 1u; // a difference channel has one more
    return channels * ((samples * bits + 7) / 8 + SUBFRAME_SPARE_BYTES);
}

// 1: a frame header begins at `p`; 0: none does; -1: more bytes are needed.
static int parse_header(const uint8_t *p, size_t len, header_t *header)
{
    if ((len > 0 && p[0] != 0xff) || (len > 1 && (p[1] & 0xfe) != 0xf8)) {
        return 0;
    }
    if (len < 5) {
        return -1;
    }
    const unsigned size_code = p[2] >> 4;
    const unsigned rate_code = p[2] & 0x0f;
    const size_t number_bytes = number_length(p[4]);
    if (size_code == 0 || rate_code == 0x0f || (p[3] >> 4) > 10 || (p[3] & 1)
        || number_bytes == 0) {
        return 0;
    }
    const size_t size_bytes = size_code == 6 ? 1 : size_code == 7 ? 2 : 0;
    const size_t rate_bytes = rate_code == 12 ? 1 : rate_code > 12 ? 2 : 0;
    const size_t bytes = 4 + number_bytes + size_bytes + rate_bytes + 1;
    if (len < bytes) {
        return -1;
    }
    if (crc8(p, bytes - 1) != p[bytes - 1]) {
        return 0;
    }
    const uint32_t samples = block_samples(size_code, p + 4 + number_bytes);
    *header =
        (header_t){.bytes = bytes,
                   .number_bytes = number_bytes,
                   .samples = samples,
                   .bound = bytes + CRC16_BYTES + frame_bound(p[3] >> 4, (p[3] >> 1) & 7, samples),
                   .by_sample = p[1] & 1};
    return 1;
}

// The coded form of `value`, as FLAC's UTF-8. Returns its length.
static size_t put_number(uint8_t *out, uint64_t value)
{
    if (value < 0x80) {
        out[0] = (uint8_t)value;
        return 1;
    }
    size_t length = 2;
    while (length < NUMBER_BYTES_MAX && value >= (1ULL << (5 * length + 1))) {
        length++;
    }
    for (size_t i = length - 1; i > 0; i--) {
        out[i] = (uint8_t)(0x80 | (value & 0x3f));
        value >>= 6;
    }
    out[0] = (uint8_t)((0xff << (8 - length)) | value);
    return length;
}

static void drop(flac_t *flac, size_t count)
{
    uint8_t *in = flac->data + HEADROOM;
    memmove(in, in + count, flac->len - count);
    flac->len -= count;
    flac->scan = 0;
    flac->summed = 0;
    flac->sum = 0;
}

static uint16_t sum_to(flac_t *flac, size_t end)
{
    const uint8_t *in = flac->data + HEADROOM;
    while (flac->summed < end) {
        flac->sum = crc16_add(flac->sum, in[flac->summed++]);
    }
    return flac->sum;
}

// Where the frame at the start of the input ends: at a header before which its
// checksum is right. 0: not in what has been read.
static size_t frame_end(flac_t *flac, const header_t *header)
{
    const uint8_t *in = flac->data + HEADROOM;
    const size_t first = header->bytes + 1 + CRC16_BYTES;
    if (flac->scan < first) {
        flac->scan = first;
    }
    for (; flac->scan < flac->len; flac->scan++) {
        if (in[flac->scan] != 0xff) {
            continue;
        }
        header_t next;
        const int found = parse_header(in + flac->scan, flac->len - flac->scan, &next);
        if (found < 0) {
            return 0;
        }
        const size_t body = flac->scan - CRC16_BYTES;
        if (found > 0 && sum_to(flac, body) == be16(in + body)) {
            return flac->scan;
        }
    }
    return 0;
}

// The last frame of a stream has no header behind it.
static bool whole_to_the_end(flac_t *flac, const header_t *header)
{
    if (flac->len < header->bytes + 1 + CRC16_BYTES) {
        return false;
    }
    const size_t body = flac->len - CRC16_BYTES;
    return sum_to(flac, body) == be16(flac->data + HEADROOM + body);
}

// Writes the new number into the frame that ends at `end` and gives it out.
static void renumber(flac_t *flac, const header_t *header, size_t end)
{
    uint8_t *in = flac->data + HEADROOM;
    uint8_t fresh[HEADER_BYTES_MAX + NUMBER_BYTES_MAX];
    memcpy(fresh, in, 4);
    size_t n = 4 + put_number(fresh + 4, flac->number);
    const size_t behind = 4 + header->number_bytes; // block size and rate
    memcpy(fresh + n, in + behind, header->bytes - 1 - behind);
    n += header->bytes - 1 - behind;
    fresh[n] = crc8(fresh, n);
    n++;
    uint8_t *start = in + header->bytes - n;
    memcpy(start, fresh, n);
    uint16_t sum = 0;
    for (const uint8_t *p = start; p < in + end - CRC16_BYTES; p++) {
        sum = crc16_add(sum, *p);
    }
    in[end - 2] = (uint8_t)(sum >> 8);
    in[end - 1] = (uint8_t)sum;
    flac->number += header->by_sample ? header->samples : 1;
    flac->out = start;
    flac->out_len = (size_t)(in + end - start);
    flac->used = end;
    flac->resyncs = 0;
    flac->lost = 0;
}

// Drops what stands before the next header. False if more input is needed.
static bool find_header(flac_t *flac, header_t *header)
{
    const uint8_t *in = flac->data + HEADROOM;
    size_t at = 0;
    int found = 0;
    while (at < flac->len && (found = parse_header(in + at, flac->len - at, header)) == 0) {
        at++;
    }
    if (at > 0) {
        flac->lost += at;
        drop(flac, at);
    }
    return found > 0;
}

// The frame at the start of the input is damaged: go on at the next header.
static void give_up_frame(flac_t *flac)
{
    flac->resyncs++;
    flac->lost++;
    drop(flac, 1);
}

// Sets up the next frame to give. 1: done; 0: the stream has ended; -1: it failed.
static int next_frame(flac_t *flac)
{
    if (flac->used > 0) {
        drop(flac, flac->used);
        flac->used = 0;
    }
    for (;;) {
        if (flac->resyncs > RESYNCS_MAX || flac->lost > LOST_BYTES_MAX) {
            return -1;
        }
        header_t header;
        const bool begins = find_header(flac, &header);
        const size_t end = begins ? frame_end(flac, &header) : 0;
        if (end > 0) {
            renumber(flac, &header, end);
            return 1;
        }
        // Longer than a frame can be.
        if (flac->len == FRAME_BYTES_MAX
            || (begins && flac->len > header.bound + HEADER_BYTES_MAX)) {
            give_up_frame(flac);
            continue;
        }
        const size_t room = FRAME_BYTES_MAX - flac->len;
        const int got = flac->inner->read(flac->inner, flac->data + HEADROOM + flac->len,
                                          room < READ_BYTES ? room : READ_BYTES);
        if (got < 0) {
            return -1;
        }
        if (got == 0) {
            if (!begins) {
                return 0;
            }
            if (whole_to_the_end(flac, &header)) {
                renumber(flac, &header, flac->len);
                return 1;
            }
            give_up_frame(flac); // there may be whole frames behind it
            continue;
        }
        flac->len += (size_t)got;
    }
}

static int hand_out(flac_t *flac, void *buffer, size_t len)
{
    const size_t count = len < flac->out_len ? len : flac->out_len;
    memcpy(buffer, flac->out, count);
    flac->out += count;
    flac->out_len -= count;
    flac->given += count;
    return (int)count;
}

// The magic and the metadata blocks. 0 also when the header is over.
static int pass_header(flac_t *flac, void *buffer, size_t len)
{
    if (flac->meta_left > 0) {
        const int got = flac->inner->read(flac->inner, buffer,
                                          len < flac->meta_left ? len : flac->meta_left);
        if (got > 0) {
            flac->meta_left -= (size_t)got;
            flac->given += (size_t)got;
        }
        return got;
    }
    if (flac->meta_done) {
        flac->in_frames = true;
        return 0;
    }
    size_t got = 0;
    if (aka_src_read_full(flac->inner, flac->block_head, BLOCK_HEAD_BYTES, &got) != ESP_OK) {
        return -1;
    }
    if (got < BLOCK_HEAD_BYTES) {
        return 0;
    }
    const uint8_t *head = flac->block_head;
    flac->meta_done = head[0] & LAST_BLOCK;
    flac->meta_left = (size_t)head[1] << 16 | (size_t)head[2] << 8 | head[3];
    flac->out = head;
    flac->out_len = BLOCK_HEAD_BYTES;
    return hand_out(flac, buffer, len);
}

static int flac_read(aka_src_t *src, void *buffer, size_t len)
{
    flac_t *flac = (flac_t *)src;
    if (len == 0) {
        return 0;
    }
    if (flac->out_len > 0) {
        return hand_out(flac, buffer, len);
    }
    if (!flac->in_frames) {
        const int got = pass_header(flac, buffer, len);
        if (got != 0 || !flac->in_frames) {
            return got;
        }
    }
    const int ready = next_frame(flac);
    return ready > 0 ? hand_out(flac, buffer, len) : ready;
}

static esp_err_t flac_seek(aka_src_t *src, uint64_t offset)
{
    (void)src;
    (void)offset;
    return ESP_ERR_NOT_SUPPORTED;
}

static uint64_t flac_tell(aka_src_t *src)
{
    return ((const flac_t *)src)->given;
}

static int64_t flac_size(aka_src_t *src)
{
    (void)src;
    return AKA_SRC_SIZE_UNKNOWN;
}

static void flac_close(aka_src_t *src)
{
    flac_t *flac = (flac_t *)src;
    flac->inner->close(flac->inner);
    aka_mpd_port_free(flac);
}

esp_err_t aka_mpd_flac_wrap(aka_src_t *inner, aka_src_t **out)
{
    flac_t *flac = aka_mpd_port_alloc(sizeof(*flac));
    if (flac == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(flac, 0, offsetof(flac_t, data));
    flac->base = (aka_src_t){.read = flac_read,
                             .seek = flac_seek,
                             .tell = flac_tell,
                             .size = flac_size,
                             .close = flac_close,
                             .seekable = false};
    flac->inner = inner;
    flac->meta_left = MAGIC_BYTES;
    *out = &flac->base;
    return ESP_OK;
}
