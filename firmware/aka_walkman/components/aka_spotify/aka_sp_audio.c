#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "aka_sp_audio.h"
#include "aka_sp_crypto.h"
#include "aka_sp_mem.h"

#define WAIT_SLICE_MS 20
#define RETRY_MS 500
#define FAILURES_MAX 5
#define NO_CHUNK (-1)

typedef enum { EMPTY, LOADING, READY } chunk_state_t;

typedef struct {
    int64_t index; // of the chunk in the file
    uint32_t len;
    uint32_t used; // when last read
    chunk_state_t state;
} chunk_t;

struct aka_sp_audio {
    aka_src_t base;
    aka_sp_audio_io_t io;
    uint8_t key[AKA_SP_KEY_BYTES];
    uint8_t *data; // AKA_SP_CHUNKS chunks
    chunk_t chunks[AKA_SP_CHUNKS];
    uint64_t total;  // of the file; 0 until the first chunk is there
    uint64_t offset; // of the reader, in the file
    int64_t want;    // the chunk the reader is at
    uint32_t clock;
    unsigned failures; // in a row
    bool failed;
    bool starved;
    atomic_bool stopped;
    atomic_int references;
};

// The counter block of a chunk: the fixed start value of Spotify's files, plus
// the number of the block.
static void counter(uint64_t offset, uint8_t iv[16])
{
    static const uint8_t START[16] = {0x72, 0xe0, 0x67, 0xfb, 0xdd, 0xcb, 0xcf, 0x77,
                                      0xeb, 0xe8, 0xbc, 0x64, 0x3f, 0x63, 0x0d, 0x93};
    uint64_t add = offset / 16;
    unsigned carry = 0;
    for (int i = 15; i >= 0; i--) {
        const unsigned sum = START[i] + (unsigned)(add & 0xff) + carry;
        iv[i] = (uint8_t)sum;
        carry = sum >> 8;
        add >>= 8;
    }
}

static chunk_t *find(aka_sp_audio_t *audio, int64_t index)
{
    for (int i = 0; i < AKA_SP_CHUNKS; i++) {
        if (audio->chunks[i].state != EMPTY && audio->chunks[i].index == index) {
            return &audio->chunks[i];
        }
    }
    return NULL;
}

// The first chunk from the reader's on that is not there, or NO_CHUNK.
static int64_t next_wanted(aka_sp_audio_t *audio)
{
    const int64_t end = audio->total > 0
                            ? (int64_t)((audio->total + AKA_SP_CHUNK_BYTES - 1)
                                        / AKA_SP_CHUNK_BYTES)
                            : 1; // the first one tells the size
    for (int64_t i = audio->want; i < end && i <= audio->want + AKA_SP_CHUNKS_AHEAD; i++) {
        if (find(audio, i) == NULL) {
            return i;
        }
    }
    return NO_CHUNK;
}

// An empty chunk, else the one outside the wanted range that was read longest
// ago. The range is shorter than the cache, so there is always one.
static chunk_t *victim(aka_sp_audio_t *audio)
{
    chunk_t *oldest = NULL;
    for (int i = 0; i < AKA_SP_CHUNKS; i++) {
        chunk_t *chunk = &audio->chunks[i];
        if (chunk->state == EMPTY) {
            return chunk;
        }
        const bool wanted = chunk->index >= audio->want
                            && chunk->index <= audio->want + AKA_SP_CHUNKS_AHEAD;
        if (!wanted && (oldest == NULL || chunk->used < oldest->used)) {
            oldest = chunk;
        }
    }
    return oldest;
}

bool aka_sp_audio_step(aka_sp_audio_t *audio)
{
    if (atomic_load(&audio->stopped)) {
        return false;
    }
    audio->io.lock(audio->io.ctx);
    const int64_t index = audio->failed ? NO_CHUNK : next_wanted(audio);
    chunk_t *chunk = index != NO_CHUNK ? victim(audio) : NULL;
    if (chunk != NULL) {
        *chunk = (chunk_t){.index = index, .state = LOADING, .used = audio->clock};
    }
    audio->io.unlock(audio->io.ctx);
    if (chunk == NULL) {
        return false;
    }
    uint8_t *data = audio->data + (size_t)(chunk - audio->chunks) * AKA_SP_CHUNK_BYTES;
    const uint64_t offset = (uint64_t)index * AKA_SP_CHUNK_BYTES;
    size_t got = 0;
    uint64_t total = 0;
    esp_err_t err =
        audio->io.fetch(audio->io.ctx, offset, data, AKA_SP_CHUNK_BYTES, &got, &total);
    uint8_t iv[16];
    counter(offset, iv);
    // A reply that is shorter than the file says would leave a hole.
    if (err == ESP_OK
        && (got == 0 || got > AKA_SP_CHUNK_BYTES || total <= offset
            || (got < AKA_SP_CHUNK_BYTES && offset + got != total)
            || !aka_sp_aes128_ctr(audio->key, iv, data, got))) {
        err = ESP_FAIL;
    }
    audio->io.lock(audio->io.ctx);
    if (err == ESP_OK) {
        chunk->len = (uint32_t)got;
        chunk->state = READY;
        audio->total = total;
        audio->failures = 0;
    } else {
        chunk->state = EMPTY;
        audio->failed = ++audio->failures >= FAILURES_MAX;
    }
    const bool failed = audio->failed;
    audio->io.unlock(audio->io.ctx);
    if (err != ESP_OK && !failed) {
        audio->io.wait(audio->io.ctx, RETRY_MS);
    }
    return true;
}

esp_err_t aka_sp_audio_ready(aka_sp_audio_t *audio, uint32_t timeout_ms)
{
    const uint32_t since = audio->io.now_ms(audio->io.ctx);
    for (;;) {
        audio->io.lock(audio->io.ctx);
        const chunk_t *first = find(audio, 0);
        const bool there = first != NULL && first->state == READY;
        bool ogg = false;
        if (there && first->len > AKA_SP_OGG_AT + 4) {
            const uint8_t *data =
                audio->data + (size_t)(first - audio->chunks) * AKA_SP_CHUNK_BYTES;
            ogg = memcmp(data + AKA_SP_OGG_AT, "OggS", 4) == 0;
        }
        const bool failed = audio->failed;
        audio->io.unlock(audio->io.ctx);
        if (there) {
            return ogg ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
        }
        if (failed) {
            return ESP_FAIL;
        }
        if (audio->io.now_ms(audio->io.ctx) - since >= timeout_ms
            || (audio->io.quit != NULL && audio->io.quit(audio->io.ctx))) {
            return ESP_ERR_TIMEOUT;
        }
        audio->io.wait(audio->io.ctx, WAIT_SLICE_MS);
    }
}

// Copies what the reader's chunk has from its offset on. Lock held.
static size_t copy(aka_sp_audio_t *audio, void *out, size_t len)
{
    chunk_t *chunk = find(audio, audio->want);
    if (chunk == NULL || chunk->state != READY) {
        return 0;
    }
    const size_t within = (size_t)(audio->offset % AKA_SP_CHUNK_BYTES);
    if (within >= chunk->len) {
        return 0;
    }
    const size_t n = len < chunk->len - within ? len : chunk->len - within;
    memcpy(out,
           audio->data + (size_t)(chunk - audio->chunks) * AKA_SP_CHUNK_BYTES + within, n);
    chunk->used = ++audio->clock;
    audio->offset += n;
    return n;
}

static int src_read(aka_src_t *src, void *buffer, size_t len)
{
    aka_sp_audio_t *audio = (aka_sp_audio_t *)src;
    const uint32_t since = audio->io.now_ms(audio->io.ctx);
    while (len > 0) {
        audio->io.lock(audio->io.ctx);
        const bool over = audio->total > 0 && audio->offset >= audio->total;
        audio->want = (int64_t)(audio->offset / AKA_SP_CHUNK_BYTES);
        const size_t n = over ? 0 : copy(audio, buffer, len);
        const bool failed = audio->failed;
        if (n > 0) {
            audio->starved = false;
        }
        audio->io.unlock(audio->io.ctx);
        if (n > 0) {
            return (int)n;
        }
        if (over || atomic_load(&audio->stopped)) {
            return 0;
        }
        if (failed) {
            return -1;
        }
        if (audio->io.now_ms(audio->io.ctx) - since >= AKA_SP_STARVE_MS) {
            audio->starved = true;
            return 0;
        }
        audio->io.wait(audio->io.ctx, WAIT_SLICE_MS);
    }
    return 0;
}

static esp_err_t src_seek(aka_src_t *src, uint64_t offset)
{
    aka_sp_audio_t *audio = (aka_sp_audio_t *)src;
    audio->io.lock(audio->io.ctx);
    const bool inside = audio->total == 0 || offset <= audio->total - AKA_SP_OGG_AT;
    if (inside) {
        audio->offset = offset + AKA_SP_OGG_AT;
        audio->want = (int64_t)(audio->offset / AKA_SP_CHUNK_BYTES);
    }
    audio->io.unlock(audio->io.ctx);
    return inside ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static uint64_t src_tell(aka_src_t *src)
{
    return ((aka_sp_audio_t *)src)->offset - AKA_SP_OGG_AT;
}

static int64_t src_size(aka_src_t *src)
{
    aka_sp_audio_t *audio = (aka_sp_audio_t *)src;
    audio->io.lock(audio->io.ctx);
    const uint64_t total = audio->total;
    audio->io.unlock(audio->io.ctx);
    return total > AKA_SP_OGG_AT ? (int64_t)(total - AKA_SP_OGG_AT) : AKA_SRC_SIZE_UNKNOWN;
}

static void src_close(aka_src_t *src)
{
    aka_sp_audio_t *audio = (aka_sp_audio_t *)src;
    const bool ended = audio->total > 0 && audio->offset >= audio->total;
    const bool starved = audio->starved || audio->failed;
    aka_sp_audio_stop(audio);
    if (audio->io.closed != NULL) {
        audio->io.closed(audio->io.ctx, ended, starved);
    }
    aka_sp_audio_release(audio);
}

aka_sp_audio_t *aka_sp_audio_new(const aka_sp_audio_io_t *io,
                                 const uint8_t key[AKA_SP_KEY_BYTES])
{
    aka_sp_audio_t *audio = aka_sp_calloc(1, sizeof(*audio));
    uint8_t *data = aka_sp_malloc((size_t)AKA_SP_CHUNKS * AKA_SP_CHUNK_BYTES); // PSRAM, by size
    if (audio == NULL || data == NULL) {
        free(audio);
        free(data);
        return NULL;
    }
    *audio = (aka_sp_audio_t){
        .base = {.read = src_read, .seek = src_seek, .tell = src_tell, .size = src_size,
                 .close = src_close, .seekable = true},
        .io = *io,
        .data = data,
        .offset = AKA_SP_OGG_AT,
    };
    memcpy(audio->key, key, sizeof(audio->key));
    atomic_init(&audio->stopped, false);
    atomic_init(&audio->references, 2);
    return audio;
}

aka_src_t *aka_sp_audio_src(aka_sp_audio_t *audio)
{
    return &audio->base;
}

void aka_sp_audio_stop(aka_sp_audio_t *audio)
{
    atomic_store(&audio->stopped, true);
}

bool aka_sp_audio_stopped(const aka_sp_audio_t *audio)
{
    return atomic_load(&audio->stopped);
}

void aka_sp_audio_release(aka_sp_audio_t *audio)
{
    if (atomic_fetch_sub(&audio->references, 1) != 1) {
        return;
    }
    const aka_sp_audio_io_t io = audio->io;
    memset(audio->key, 0, sizeof(audio->key));
    free(audio->data);
    free(audio);
    if (io.freed != NULL) {
        io.freed(io.ctx);
    }
}
