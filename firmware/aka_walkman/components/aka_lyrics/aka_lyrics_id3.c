// The SYLT and USLT frames of an ID3v2.3 or 2.4 tag at the start of a file. No
// length the file states is trusted: every one is checked against what is there
// and capped. Plain C, tested on the host.
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_lyrics_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define HEADER_BYTES 10
#define TAG_BYTES_MAX (16u * 1024 * 1024) // looked through, pictures included
#define CHUNK_BYTES 4096
#define FLAG_UNSYNC 0x80
#define FLAG_EXTENDED 0x40
// Of a frame's second flag byte.
#define V3_SKIP (0x80 | 0x40) // compressed or encrypted
#define V3_GROUP 0x20
#define V4_GROUP 0x40
#define V4_SKIP (0x08 | 0x04)
#define V4_UNSYNC 0x02
#define V4_LENGTH 0x01

#define SYLT_HEAD_BYTES 6 // encoding, language, time format, content type
#define SYLT_IN_MS 2
#define SYLT_CONTENT_MAX 2 // other, lyrics, transcription
#define USLT_HEAD_BYTES 4  // encoding, language

// ---------------- the tag as a stream ----------------

// Forward only. With `unsync` (ID3v2.3, the whole tag) the 0x00 after each 0xFF
// is left out.
typedef struct {
    int fd;
    uint32_t left; // bytes of the tag not yet in the chunk
    uint8_t *chunk;
    size_t length;
    size_t at;
    bool unsync;
    bool after_ff;
} tag_t;

static bool fill(tag_t *tag)
{
    if (tag->at < tag->length) {
        return true;
    }
    const size_t want = tag->left < CHUNK_BYTES ? tag->left : CHUNK_BYTES;
    const ssize_t got = want > 0 ? read(tag->fd, tag->chunk, want) : 0;
    if (got <= 0) {
        if (got < 0) {
            ESP_LOGW(AKA_LYRICS_TAG, "tag read errno=%d", errno);
        }
        tag->left = 0;
        return false;
    }
    tag->left -= (uint32_t)got;
    tag->length = (size_t)got;
    tag->at = 0;
    return true;
}

// Up to `len` bytes into `out` (NULL: passed over); returns how many there were.
static size_t take(tag_t *tag, uint8_t *out, size_t len)
{
    size_t done = 0;
    while (done < len) {
        const size_t buffered = tag->length - tag->at;
        // What is not wanted, a picture for one, is not read.
        if (out == NULL && !tag->unsync && buffered == 0 && len - done > CHUNK_BYTES) {
            const size_t skip = len - done < tag->left ? len - done : tag->left;
            if (lseek(tag->fd, (off_t)skip, SEEK_CUR) < 0) {
                tag->left = 0;
                break;
            }
            tag->left -= (uint32_t)skip;
            done += skip;
            break;
        }
        if (!fill(tag)) {
            break;
        }
        if (tag->unsync) {
            const uint8_t byte = tag->chunk[tag->at++];
            const bool drop = tag->after_ff && byte == 0x00;
            tag->after_ff = byte == 0xff;
            if (!drop) {
                if (out != NULL) {
                    out[done] = byte;
                }
                done++;
            }
            continue;
        }
        const size_t ready = tag->length - tag->at;
        const size_t count = len - done < ready ? len - done : ready;
        if (out != NULL) {
            memcpy(out + done, tag->chunk + tag->at, count);
        }
        tag->at += count;
        done += count;
    }
    return done;
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t syncsafe(const uint8_t *p)
{
    return (uint32_t)p[0] << 21 | (uint32_t)p[1] << 14 | (uint32_t)p[2] << 7 | p[3];
}

static bool is_syncsafe(const uint8_t *p)
{
    return ((p[0] | p[1] | p[2] | p[3]) & 0x80) == 0;
}

// ---------------- the frames ----------------

// The bytes of the string at `data` with its terminator, `len` without one.
static size_t string_bytes(aka_lyrics_encoding_t encoding, const uint8_t *data, size_t len)
{
    const size_t unit = aka_lyrics_unit(encoding);
    for (size_t i = 0; i + unit <= len; i += unit) {
        if (data[i] == 0 && (unit == 1 || data[i + 1] == 0)) {
            return i + unit;
        }
    }
    return len;
}

typedef struct {
    aka_lyrics_encoding_t encoding;
    const uint8_t *data; // the entries
    size_t len;
    size_t at;
    bool big_endian;
    char *text; // of the entry just read, decoded
    size_t text_len;
    uint32_t ms;
} entries_t;

// One SYLT entry: a terminated string and four bytes of time.
static bool next_entry(entries_t *entries)
{
    const size_t left = entries->len - entries->at;
    const uint8_t *from = entries->data + entries->at;
    const size_t text_bytes = string_bytes(entries->encoding, from, left);
    if (left < 4 || text_bytes > left - 4) {
        return false;
    }
    entries->text_len = aka_lyrics_decode(entries->encoding, from, text_bytes, &entries->big_endian,
                                          entries->text);
    entries->ms = be32(from + text_bytes);
    entries->at += text_bytes + 4;
    return true;
}

static bool starts_a_line(const char *text)
{
    return text[0] == '\n' || text[0] == '\r';
}

// Whether the frame marks its lines with line breaks, so that the entries in
// between are syllables of one.
static bool marks_lines(entries_t entries)
{
    for (bool first = true; next_entry(&entries); first = false) {
        if (!first && starts_a_line(entries.text)) {
            return true;
        }
    }
    return false;
}

static void add_entries(entries_t entries, aka_lyrics_builder_t *builder)
{
    const bool marked = marks_lines(entries);
    aka_lyrics_buffer_t line;
    aka_lyrics_buffer_clear(&line);
    uint32_t line_ms = 0;
    bool open = false;
    while (next_entry(&entries)) {
        if (open && (!marked || starts_a_line(entries.text))) {
            aka_lyrics_builder_line(builder, line_ms, aka_lyrics_builder_text(builder, &line));
            aka_lyrics_buffer_clear(&line);
            open = false;
        }
        const size_t breaks = strspn(entries.text, "\r\n");
        line_ms = open ? line_ms : entries.ms;
        open = true;
        aka_lyrics_buffer_add(&line, entries.text + breaks, entries.text_len - breaks);
    }
    if (open) {
        aka_lyrics_builder_line(builder, line_ms, aka_lyrics_builder_text(builder, &line));
    }
}

// Each line of `text`; blank ones at the start are left out.
static void add_lines(const char *text, aka_lyrics_builder_t *builder)
{
    aka_lyrics_buffer_t line;
    for (const char *at = text; *at != '\0';) {
        const size_t length = strcspn(at, "\r\n");
        aka_lyrics_buffer_clear(&line);
        aka_lyrics_buffer_add(&line, at, length);
        if (builder->doc.count > 0 || line.bytes > 0) {
            aka_lyrics_builder_line(builder, 0, aka_lyrics_builder_text(builder, &line));
        }
        at += length;
        at += at[0] == '\r' && at[1] == '\n' ? 2 : at[0] != '\0' ? 1 : 0;
    }
}

// A SYLT or USLT body as lyrics; *out stays all zero if it holds none.
static esp_err_t parse_body(const uint8_t *body, size_t len, bool synced, aka_lyrics_t *out)
{
    const size_t head = synced ? SYLT_HEAD_BYTES : USLT_HEAD_BYTES;
    if (len <= head || body[0] > AKA_LYRICS_UTF8
        || (synced && (body[4] != SYLT_IN_MS || body[5] > SYLT_CONTENT_MAX))) {
        return ESP_OK; // times in MPEG frames are not supported
    }
    const aka_lyrics_encoding_t encoding = (aka_lyrics_encoding_t)body[0];
    char *text = aka_lyrics_alloc(2 * len + 1);
    aka_lyrics_builder_t builder;
    // A line takes no more than its bytes as UTF-8 and a terminator.
    if (text == NULL
        || aka_lyrics_builder_init(&builder, 2 * len + AKA_LYRICS_LINES_MAX + 1) != ESP_OK) {
        heap_caps_free(text);
        return ESP_ERR_NO_MEM;
    }
    // The content descriptor comes first; its byte order mark counts on.
    bool big_endian = false;
    const size_t descriptor = string_bytes(encoding, body + head, len - head);
    (void)aka_lyrics_decode(encoding, body + head, descriptor, &big_endian, text);
    const uint8_t *rest = body + head + descriptor;
    const size_t rest_len = len - head - descriptor;
    if (synced) {
        add_entries((entries_t){.encoding = encoding,
                                .data = rest,
                                .len = rest_len,
                                .big_endian = big_endian,
                                .text = text},
                    &builder);
    } else {
        (void)aka_lyrics_decode(encoding, rest, rest_len, &big_endian, text);
        add_lines(text, &builder);
    }
    aka_lyrics_builder_finish(&builder, synced ? AKA_LYRICS_SYLT : AKA_LYRICS_USLT, synced, out);
    heap_caps_free(text);
    return ESP_OK;
}

// ---------------- the walk ----------------

// How much of a tag that says it has `size` bytes is looked through.
static uint32_t tag_bytes(int fd, uint32_t size)
{
    struct stat info;
    const off_t there = fstat(fd, &info) == 0 && info.st_size > HEADER_BYTES
                            ? info.st_size - HEADER_BYTES
                            : 0;
    const uint32_t stated = size < TAG_BYTES_MAX ? size : TAG_BYTES_MAX;
    return (uint64_t)there < stated ? (uint32_t)there : stated;
}

// Reads the `size` bytes of a lyrics frame (as many as are kept) and parses it.
static esp_err_t take_lyrics(tag_t *tag, uint32_t size, uint8_t flags, int version, bool tag_unsync,
                             bool synced, aka_lyrics_t *out)
{
    const bool v4 = version == 4;
    size_t extra = (flags & (v4 ? V4_GROUP : V3_GROUP)) != 0 ? 1 : 0;
    extra += v4 && (flags & V4_LENGTH) != 0 ? 4 : 0;
    if ((flags & (v4 ? V4_SKIP : V3_SKIP)) != 0 || extra >= size) {
        (void)take(tag, NULL, size);
        return ESP_OK;
    }
    (void)take(tag, NULL, extra);
    const size_t payload = size - extra;
    const size_t kept = payload < AKA_LYRICS_FILE_BYTES_MAX ? payload : AKA_LYRICS_FILE_BYTES_MAX;
    uint8_t *body = aka_lyrics_alloc(kept);
    if (body == NULL) {
        return ESP_ERR_NO_MEM;
    }
    size_t got = take(tag, body, kept);
    (void)take(tag, NULL, payload - kept);
    // 2.4 unsynchronises frame by frame.
    if (v4 && (tag_unsync || (flags & V4_UNSYNC) != 0)) {
        size_t used = 0;
        for (size_t i = 0; i < got; i++) {
            if (!(i > 0 && body[i - 1] == 0xff && body[i] == 0x00)) {
                body[used++] = body[i];
            }
        }
        got = used;
    }
    const esp_err_t err = parse_body(body, got, synced, out);
    heap_caps_free(body);
    return err;
}

static bool valid_id(const uint8_t *id)
{
    for (int i = 0; i < 4; i++) {
        if (!((id[i] >= 'A' && id[i] <= 'Z') || (id[i] >= '0' && id[i] <= '9'))) {
            return false;
        }
    }
    return true;
}

// The first SYLT that says something ends the walk; else the first USLT does
// for the result.
static esp_err_t walk(tag_t *tag, int version, bool tag_unsync, aka_lyrics_t *out)
{
    uint8_t header[HEADER_BYTES];
    aka_lyrics_t unsynced = {0};
    // Fewer than ten bytes, or a zero, is the padding.
    while (take(tag, header, sizeof(header)) == sizeof(header) && valid_id(header)) {
        const bool plain = version == 3 || !is_syncsafe(header + 4);
        const uint32_t size = plain ? be32(header + 4) : syncsafe(header + 4);
        const uint32_t there = tag->left + (uint32_t)(tag->length - tag->at);
        if (size > there) {
            break;
        }
        const bool sylt = memcmp(header, "SYLT", 4) == 0;
        if (!sylt && (memcmp(header, "USLT", 4) != 0 || unsynced.count > 0)) {
            if (take(tag, NULL, size) != size) {
                break;
            }
            continue;
        }
        aka_lyrics_t found = {0};
        const esp_err_t err = take_lyrics(tag, size, header[9], version, tag_unsync, sylt, &found);
        if (err != ESP_OK) {
            aka_lyrics_free(&unsynced);
            return err;
        }
        if (sylt && found.count > 0) {
            aka_lyrics_free(&unsynced);
            *out = found;
            return ESP_OK;
        }
        if (!sylt) {
            unsynced = found;
        }
    }
    *out = unsynced;
    return ESP_OK;
}

static void skip_extended_header(tag_t *tag, int version)
{
    uint8_t size[4];
    if (take(tag, size, sizeof(size)) != sizeof(size)) {
        return;
    }
    // 2.3 leaves the size field out of the size, 2.4 counts it.
    const uint32_t rest = version == 3 ? be32(size) : syncsafe(size) >= 4 ? syncsafe(size) - 4 : 0;
    (void)take(tag, NULL, rest);
}

esp_err_t aka_lyrics_id3_load(const char *path, aka_lyrics_t *out)
{
    *out = (aka_lyrics_t){0};
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        ESP_LOGW(AKA_LYRICS_TAG, "open errno=%d", errno);
        return ESP_OK;
    }
    esp_err_t err = ESP_OK;
    uint8_t header[HEADER_BYTES];
    if (read(fd, header, sizeof(header)) == (ssize_t)sizeof(header) && memcmp(header, "ID3", 3) == 0
        && (header[3] == 3 || header[3] == 4) && is_syncsafe(header + 6)) {
        const uint32_t size = syncsafe(header + 6);
        const bool unsync = (header[5] & FLAG_UNSYNC) != 0;
        tag_t tag = {.fd = fd,
                     .left = tag_bytes(fd, size),
                     .chunk = aka_lyrics_alloc(CHUNK_BYTES),
                     .unsync = unsync && header[3] == 3};
        if (tag.chunk == NULL) {
            err = ESP_ERR_NO_MEM;
        } else {
            if ((header[5] & FLAG_EXTENDED) != 0) {
                skip_extended_header(&tag, header[3]);
            }
            err = walk(&tag, header[3], unsync, out);
            heap_caps_free(tag.chunk);
        }
    }
    if (close(fd) != 0) {
        ESP_LOGW(AKA_LYRICS_TAG, "close errno=%d", errno);
    }
    return err;
}
