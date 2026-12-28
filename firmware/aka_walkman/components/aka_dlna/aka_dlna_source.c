// See aka_dlna_source.h. Plain C, tested on the host.
#include <stdatomic.h>
#include <string.h>
#include <strings.h>

#include "aka_dlna_source.h"

#define COPY_MS 11000 // within what a control point's Seek is left waiting
#define COPY_CHUNK 4096
#define WAV_HEADER 44
#define L16_RATE_MIN 8000
#define L16_RATE_MAX 192000

// ---------------- the ranged file ----------------

typedef struct {
    aka_src_t base;
    aka_dlna_get_t *get; // NULL: not connected
    uint64_t at;         // where `get` is
    uint64_t offset;     // where the reader is
    int64_t total;
    uint32_t credit_ms; // that the reader may still be kept waiting
    aka_dlna_source_closed_fn closed;
    void *ctx;
    char url[];
} range_t;

static void disconnect(range_t *range)
{
    aka_dlna_get_close(range->get);
    range->get = NULL;
}

// Puts the connection at the reader's place. A short step forward is over what
// has arrived; else it is asked for anew.
static bool reach(range_t *range, uint32_t wait_ms)
{
    if (range->get != NULL && range->offset > range->at && range->offset - range->at <= INT32_MAX
        && aka_dlna_get_skip(range->get, (size_t)(range->offset - range->at))) {
        range->at = range->offset;
    }
    if (range->get != NULL && range->at == range->offset) {
        return true;
    }
    disconnect(range);
    aka_dlna_answer_t answer;
    range->get = aka_dlna_get_open(range->url, range->offset, wait_ms, &answer);
    range->at = range->offset;
    return range->get != NULL;
}

typedef bool (*give_up_fn)(void *ctx);

// The player's task may still be reading when the limit is lifted, so give_up is
// loaded once; it is set last and the rest is read only after it.
static struct {
    _Atomic(give_up_fn) give_up; // NULL: no limit
    void *ctx;
    uint32_t since;
    uint32_t ms;
} limit;

void aka_dlna_source_limit(uint32_t ms, bool (*give_up)(void *ctx), void *ctx)
{
    limit.since = aka_dlna_get_now_ms();
    limit.ms = ms;
    limit.ctx = ctx;
    atomic_store(&limit.give_up, give_up);
}

void aka_dlna_source_unlimit(void)
{
    atomic_store(&limit.give_up, NULL);
}

static bool over_limit(void)
{
    const give_up_fn give_up = atomic_load(&limit.give_up);
    return give_up != NULL
           && (aka_dlna_get_now_ms() - limit.since >= limit.ms || give_up(limit.ctx));
}

// Connects if need be and reads once, within the credit. The bytes, or what
// aka_dlna_get_read() says; *connected false if there is no connection.
static int fetch(range_t *range, void *buffer, size_t len, bool *connected)
{
    const uint32_t since = aka_dlna_get_now_ms();
    int got = AKA_DLNA_GET_STALLED;
    *connected = reach(range, range->credit_ms);
    const uint32_t reaching = aka_dlna_get_now_ms() - since;
    if (*connected && reaching < range->credit_ms) {
        got = aka_dlna_get_read(range->get, buffer, len, range->credit_ms - reaching);
    }
    const uint32_t waited = aka_dlna_get_now_ms() - since;
    range->credit_ms -= waited < range->credit_ms ? waited : range->credit_ms;
    if (got > 0) {
        aka_dlna_get_alive();
        const uint32_t back = range->credit_ms + (uint32_t)got / AKA_DLNA_BYTES_PER_WAIT_MS;
        range->credit_ms = back < AKA_DLNA_WAIT_CREDIT_MS ? back : AKA_DLNA_WAIT_CREDIT_MS;
    }
    return got;
}

static int range_read(aka_src_t *src, void *buffer, size_t len)
{
    range_t *range = (range_t *)src;
    if (range->total >= 0 && range->offset >= (uint64_t)range->total) {
        return 0;
    }
    if (over_limit()) {
        return -1;
    }
    // Twice: a connection that the server has let go of is made again. Not after
    // a stall: the player cannot wait that long.
    for (int attempt = 0; attempt < 2 && range->credit_ms > 0; attempt++) {
        bool connected = false;
        const int got = fetch(range, buffer, len, &connected);
        if (got > 0) {
            range->at += (uint64_t)got;
            range->offset += (uint64_t)got;
            return got;
        }
        if (!connected) {
            break;
        }
        disconnect(range);
        if (got == AKA_DLNA_GET_STALLED) {
            return -1;
        }
        if (!range->base.seekable || range->total < 0) {
            break; // it cannot go on where it was, or that was the end
        }
    }
    return range->total < 0 ? 0 : -1;
}

static esp_err_t range_seek(aka_src_t *src, uint64_t offset)
{
    range_t *range = (range_t *)src;
    if (!src->seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (offset > (uint64_t)range->total) {
        return ESP_ERR_INVALID_SIZE;
    }
    range->offset = offset; // the next read goes there
    return ESP_OK;
}

static uint64_t range_tell(aka_src_t *src)
{
    return ((range_t *)src)->offset;
}

static int64_t range_size(aka_src_t *src)
{
    const range_t *range = (const range_t *)src;
    return range->total >= 0 ? range->total : AKA_SRC_SIZE_UNKNOWN;
}

static void range_close(aka_src_t *src)
{
    range_t *range = (range_t *)src;
    disconnect(range);
    if (range->closed != NULL) {
        range->closed(range->ctx);
    }
    aka_dlna_get_release(range);
}

esp_err_t aka_dlna_range_open(const char *url, aka_dlna_source_closed_fn closed, void *ctx,
                              aka_src_t **out, aka_dlna_answer_t *answer)
{
    *answer = (aka_dlna_answer_t){.total = -1};
    const size_t len = strlen(url);
    range_t *range = aka_dlna_get_alloc(sizeof(*range) + len + 1);
    if (range == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(range, 0, sizeof(*range));
    memcpy(range->url, url, len + 1);
    range->get = aka_dlna_get_open(url, 0, UINT32_MAX, answer);
    if (range->get == NULL) {
        aka_dlna_get_release(range);
        return ESP_FAIL;
    }
    range->total = answer->total;
    range->base = (aka_src_t){.read = range_read,
                              .seek = range_seek,
                              .tell = range_tell,
                              .size = range_size,
                              .close = range_close,
                              .seekable = answer->ranges && answer->total >= 0};
    range->closed = closed;
    range->credit_ms = AKA_DLNA_WAIT_CREDIT_MS;
    range->ctx = ctx;
    *out = &range->base;
    return ESP_OK;
}

// ---------------- the file in memory ----------------

typedef struct {
    aka_src_t base;
    size_t len;
    size_t offset;
    aka_dlna_source_closed_fn closed;
    void *ctx;
    uint8_t data[];
} copy_t;

static int copy_read(aka_src_t *src, void *buffer, size_t len)
{
    copy_t *copy = (copy_t *)src;
    const size_t left = copy->len - copy->offset;
    const size_t n = len < left ? len : left;
    memcpy(buffer, copy->data + copy->offset, n);
    copy->offset += n;
    return (int)n;
}

static esp_err_t copy_seek(aka_src_t *src, uint64_t offset)
{
    copy_t *copy = (copy_t *)src;
    if (offset > copy->len) {
        return ESP_ERR_INVALID_SIZE;
    }
    copy->offset = (size_t)offset;
    return ESP_OK;
}

static uint64_t copy_tell(aka_src_t *src)
{
    return ((copy_t *)src)->offset;
}

static int64_t copy_size(aka_src_t *src)
{
    return (int64_t)((copy_t *)src)->len;
}

static void copy_close(aka_src_t *src)
{
    copy_t *copy = (copy_t *)src;
    if (copy->closed != NULL) {
        copy->closed(copy->ctx);
    }
    aka_dlna_get_release(copy);
}

esp_err_t aka_dlna_copy_open(const char *url, size_t max, bool (*give_up)(void *ctx),
                             void *give_up_ctx, aka_dlna_source_closed_fn closed, void *ctx,
                             aka_src_t **out)
{
    const uint32_t since = aka_dlna_get_now_ms();
    aka_dlna_answer_t answer;
    aka_dlna_get_t *get = aka_dlna_get_open(url, 0, UINT32_MAX, &answer);
    if (get == NULL) {
        return ESP_FAIL;
    }
    esp_err_t err = ESP_OK;
    copy_t *copy = NULL;
    if (answer.total <= 0 || (uint64_t)answer.total > max) {
        err = ESP_ERR_INVALID_SIZE;
    } else {
        copy = aka_dlna_get_alloc(sizeof(*copy) + (size_t)answer.total);
        err = copy != NULL ? ESP_OK : ESP_ERR_NO_MEM;
    }
    size_t have = 0;
    while (err == ESP_OK && have < (size_t)answer.total) {
        if (give_up(give_up_ctx) || aka_dlna_get_now_ms() - since >= COPY_MS) {
            err = ESP_ERR_TIMEOUT;
            break;
        }
        const size_t left = (size_t)answer.total - have;
        const int got = aka_dlna_get_read(get, copy->data + have,
                                          left < COPY_CHUNK ? left : COPY_CHUNK, UINT32_MAX);
        if (got <= 0) {
            err = ESP_FAIL;
            break;
        }
        have += (size_t)got;
    }
    aka_dlna_get_close(get);
    if (err != ESP_OK) {
        aka_dlna_get_release(copy);
        return err;
    }
    copy->base = (aka_src_t){.read = copy_read,
                             .seek = copy_seek,
                             .tell = copy_tell,
                             .size = copy_size,
                             .close = copy_close,
                             .seekable = true};
    copy->len = have;
    copy->offset = 0;
    copy->closed = closed;
    copy->ctx = ctx;
    *out = &copy->base;
    return ESP_OK;
}

// ---------------- L16 ----------------

// The value of ";name=<number>" in a MIME type, or `fallback`.
static uint32_t parameter(const char *mime, const char *name, uint32_t fallback)
{
    const size_t n = strlen(name);
    for (const char *at = strchr(mime, ';'); at != NULL; at = strchr(at + 1, ';')) {
        const char *from = at + 1 + strspn(at + 1, " ");
        if (strncasecmp(from, name, n) == 0 && from[n] == '=') {
            uint32_t value = 0;
            for (from += n + 1; *from >= '0' && *from <= '9' && value <= L16_RATE_MAX; from++) {
                value = value * 10 + (uint32_t)(*from - '0');
            }
            return value;
        }
    }
    return fallback;
}

bool aka_dlna_l16_format(const char *mime, uint32_t *rate, unsigned *channels)
{
    if (strncasecmp(mime, "audio/l16", 9) != 0 || (mime[9] != '\0' && mime[9] != ';')) {
        return false;
    }
    *rate = parameter(mime, "rate", 44100);
    *channels = (unsigned)parameter(mime, "channels", 2);
    return *rate >= L16_RATE_MIN && *rate <= L16_RATE_MAX && *channels >= 1 && *channels <= 2;
}

typedef struct {
    aka_src_t base;
    aka_src_t *inner;
    uint64_t offset; // in the WAV file
    uint8_t header[WAV_HEADER];
    uint8_t pair[2]; // the sample that the reader is in the middle of, swapped
} l16_t;

static void le(uint8_t *out, uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        out[i] = (uint8_t)(value >> (8 * i));
    }
}

static void wav_header(uint8_t out[WAV_HEADER], uint32_t rate, unsigned channels, int64_t size)
{
    // UINT32_MAX is a stream's length for the WAV decoder.
    const bool known = size >= 0 && size < (int64_t)UINT32_MAX - WAV_HEADER;
    const uint32_t data = known ? (uint32_t)size : UINT32_MAX;
    memcpy(out, "RIFF", 4);
    le(out + 4, known ? data + WAV_HEADER - 8 : UINT32_MAX, 4);
    memcpy(out + 8, "WAVEfmt ", 8);
    le(out + 16, 16, 4);
    le(out + 20, 1, 2); // PCM
    le(out + 22, channels, 2);
    le(out + 24, rate, 4);
    le(out + 28, rate * channels * 2, 4);
    le(out + 32, channels * 2, 2);
    le(out + 34, 16, 2);
    memcpy(out + 36, "data", 4);
    le(out + 40, data, 4);
}

// Up to `len` (even) bytes of whole samples of `inner`, not yet swapped. Half a
// sample at the very end is left out.
static int read_whole(l16_t *l16, uint8_t *out, size_t len)
{
    size_t have = 0;
    do {
        const int got = l16->inner->read(l16->inner, out + have, len - have);
        if (got <= 0) {
            return have > 1 ? (int)(have & ~(size_t)1) : got;
        }
        have += (size_t)got;
    } while ((have & 1) != 0);
    return (int)have;
}

static void swap(uint8_t *samples, size_t len)
{
    for (size_t i = 0; i + 1 < len; i += 2) {
        const uint8_t first = samples[i];
        samples[i] = samples[i + 1];
        samples[i + 1] = first;
    }
}

static int fill_pair(l16_t *l16)
{
    const int got = read_whole(l16, l16->pair, sizeof(l16->pair));
    swap(l16->pair, got > 0 ? (size_t)got : 0);
    return got;
}

static int l16_read(aka_src_t *src, void *buffer, size_t len)
{
    l16_t *l16 = (l16_t *)src;
    uint8_t *out = buffer;
    int got = 0;
    if (len == 0) {
        return 0;
    }
    if (l16->offset < WAV_HEADER) {
        const size_t left = WAV_HEADER - (size_t)l16->offset;
        got = (int)(len < left ? len : left);
        memcpy(out, l16->header + l16->offset, (size_t)got);
    } else if (((l16->offset - WAV_HEADER) & 1) != 0) {
        out[0] = l16->pair[1];
        got = 1;
    } else if (len == 1) {
        got = fill_pair(l16);
        if (got > 0) {
            out[0] = l16->pair[0];
            got = 1;
        }
    } else {
        got = read_whole(l16, out, len & ~(size_t)1);
        swap(out, got > 0 ? (size_t)got : 0);
    }
    l16->offset += got > 0 ? (uint64_t)got : 0;
    return got;
}

static esp_err_t l16_seek(aka_src_t *src, uint64_t offset)
{
    l16_t *l16 = (l16_t *)src;
    const uint64_t data = offset > WAV_HEADER ? offset - WAV_HEADER : 0;
    const esp_err_t err = l16->inner->seek(l16->inner, data & ~(uint64_t)1);
    if (err != ESP_OK) {
        return err;
    }
    if ((data & 1) != 0 && fill_pair(l16) <= 0) {
        return ESP_FAIL;
    }
    l16->offset = offset;
    return ESP_OK;
}

static uint64_t l16_tell(aka_src_t *src)
{
    return ((l16_t *)src)->offset;
}

static int64_t l16_size(aka_src_t *src)
{
    aka_src_t *inner = ((l16_t *)src)->inner;
    const int64_t size = inner->size(inner);
    return size >= 0 ? (size & ~(int64_t)1) + WAV_HEADER : AKA_SRC_SIZE_UNKNOWN;
}

static void l16_close(aka_src_t *src)
{
    l16_t *l16 = (l16_t *)src;
    l16->inner->close(l16->inner);
    aka_dlna_get_release(l16);
}

aka_src_t *aka_dlna_l16_wrap(aka_src_t *inner, uint32_t rate, unsigned channels)
{
    l16_t *l16 = aka_dlna_get_alloc(sizeof(*l16));
    if (l16 == NULL) {
        inner->close(inner);
        return NULL;
    }
    memset(l16, 0, sizeof(*l16));
    l16->base = (aka_src_t){.read = l16_read,
                            .seek = l16_seek,
                            .tell = l16_tell,
                            .size = l16_size,
                            .close = l16_close,
                            .seekable = inner->seekable};
    l16->inner = inner;
    const int64_t size = inner->size(inner);
    wav_header(l16->header, rate, channels, size >= 0 ? size & ~(int64_t)1 : -1);
    return &l16->base;
}
