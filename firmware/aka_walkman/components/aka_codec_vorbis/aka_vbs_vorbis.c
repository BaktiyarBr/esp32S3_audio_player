// Vorbis with Tremor (integer only). Plain C, tested on the host.
#include <stdbool.h>
#include <string.h>

#include "aka_vbs_arena.h"
#include "aka_vbs_codec.h"
#include "aka_vbs_priv.h"
#include "esp_log.h"
#include "ivorbiscodec.h"
#include "codec_internal.h"
#include "backends.h"

#define CHANNELS_MAX 8 // the most the mappings of the specification name
#define BIT_DEPTH 16
// Tremor's samples have 24 fraction bits: 1 << 24 is full scale.
#define SAMPLE_LIMIT (1 << 24)
#define SAMPLE_SCALE 128 // from there to left-aligned 32 bits
// The work area of one packet, allocated at open so that decoding does not: per
// channel a long block of samples, the residue's partition words (a pointer for
// every other sample at the most) and the floor's memo.
#define FLOOR_BYTES_PER_CHANNEL 2048
#define BLOCK_BYTES_SPARE (4 * 1024)
// Tremor keeps two words on the stack for every code word of a partition of
// residue type 0. No encoder comes near this; a crafted header could.
#define RESIDUE0_WORDS_MAX 512
// A header that packs a huge book into a few bytes asks for more than a decoder
// ever needs; without this much free memory nothing is opened.
#define FREE_BYTES_MIN (1024 * 1024)
#define COMMENT_HEADER_BYTES 16

typedef struct {
    aka_vbs_codec_t base;
    aka_vbs_arena_t arena; // everything Tremor allocates
    vorbis_info info;
    vorbis_comment comment;
    vorbis_dsp_state dsp;
    vorbis_block block;
    int64_t packet_number;
    bool broken; // memory ran out inside Tremor, which left its state half made
} vorbis_t;

static ogg_packet packet_of(const uint8_t *data, size_t len)
{
    // Tremor takes the bytes as not const, and only reads them.
    return (ogg_packet){.packet = (unsigned char *)data, .bytes = (long)len, .granulepos = -1};
}

static esp_err_t read_header(vorbis_t *vorbis, const uint8_t *data, size_t len, bool first)
{
    ogg_packet packet = packet_of(data, len);
    packet.b_o_s = first;
    const int result = vorbis_synthesis_headerin(&vorbis->info, &vorbis->comment, &packet);
    if (result == 0) {
        return ESP_OK;
    }
    return result == OV_EVERSION ? ESP_ERR_NOT_SUPPORTED : ESP_FAIL;
}

// Whether a residue of type 0 stays within the stack.
static bool residue_fits(const codec_setup_info *setup, const vorbis_info_residue0 *residue)
{
    int books = 0;
    for (int i = 0; i < residue->partitions; i++) {
        books += __builtin_popcount((unsigned)residue->secondstages[i]);
    }
    for (int i = 0; i < books; i++) {
        if (residue->grouping / setup->book_param[residue->booklist[i]]->dim > RESIDUE0_WORDS_MAX) {
            return false;
        }
    }
    return true;
}

// What Tremor's own checks of the setup header let through, and would crash or
// never end on: books without dimensions and oversized residue partitions.
static esp_err_t check_setup(const codec_setup_info *setup)
{
    for (int i = 0; i < setup->books; i++) {
        if (setup->book_param[i]->dim < 1) {
            return ESP_FAIL;
        }
    }
    for (int i = 0; i < setup->residues; i++) {
        if (setup->residue_type[i] == 0 && !residue_fits(setup, setup->residue_param[i])) {
            return ESP_ERR_NOT_SUPPORTED;
        }
    }
    return ESP_OK;
}

static size_t block_bytes(const vorbis_info *info)
{
    const codec_setup_info *setup = info->codec_setup;
    const size_t samples = (size_t)setup->blocksizes[1];
    const size_t per_channel = samples * sizeof(ogg_int32_t) + samples / 2 * sizeof(void *)
                               + FLOOR_BYTES_PER_CHANNEL;
    return (size_t)info->channels * per_channel + BLOCK_BYTES_SPARE;
}

// Inside the arena. The comment header is not read (tags are not this decoder's
// job, and they can hold megabytes of pictures): an empty one stands in.
static esp_err_t set_up(vorbis_t *vorbis, const aka_vbs_setup_t *setup)
{
    static const uint8_t comment[COMMENT_HEADER_BYTES] = {3,   'v', 'o', 'r', 'b', 'i',
                                                          's', 0,   0,   0,   0, // no vendor
                                                          0,   0,   0,   0, // no comments
                                                          1};             // framing
    vorbis_info_init(&vorbis->info);
    vorbis_comment_init(&vorbis->comment);
    esp_err_t err = read_header(vorbis, setup->head, setup->head_len, true);
    if (err == ESP_OK) {
        err = read_header(vorbis, comment, sizeof(comment), false);
    }
    if (err == ESP_OK) {
        err = read_header(vorbis, setup->setup, setup->setup_len, false);
    }
    if (err != ESP_OK) {
        return err;
    }
    if (vorbis->info.channels > CHANNELS_MAX) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    err = check_setup(vorbis->info.codec_setup); // the books go with the init
    if (err != ESP_OK) {
        return err;
    }
    if (vorbis_synthesis_init(&vorbis->dsp, &vorbis->info) != 0) {
        return ESP_FAIL;
    }
    vorbis_block_init(&vorbis->dsp, &vorbis->block);
    const size_t bytes = block_bytes(&vorbis->info);
    vorbis->block.localstore = aka_vbs_ogg_malloc(bytes);
    vorbis->block.localalloc = (long)bytes;
    return ESP_OK;
}

// Runs Tremor where it may allocate. `vorbis` is not changed here behind the
// setjmp, so it is still good after a longjmp.
static esp_err_t in_arena(vorbis_t *vorbis, esp_err_t (*fn)(vorbis_t *, const void *),
                          const void *argument)
{
    if (setjmp(vorbis->arena.failed) != 0) {
        aka_vbs_arena_leave();
        return ESP_ERR_NO_MEM;
    }
    aka_vbs_arena_enter(&vorbis->arena);
    const esp_err_t err = fn(vorbis, argument);
    aka_vbs_arena_leave();
    return err;
}

static esp_err_t set_up_in_arena(vorbis_t *vorbis, const void *setup)
{
    return set_up(vorbis, setup);
}

static uint32_t vorbis_available(aka_vbs_codec_t *codec)
{
    vorbis_t *vorbis = (vorbis_t *)codec;
    const int frames = vorbis_synthesis_pcmout(&vorbis->dsp, NULL);
    return frames > 0 ? (uint32_t)frames : 0;
}

static int32_t to_left_aligned(ogg_int32_t sample)
{
    if (sample >= SAMPLE_LIMIT) {
        sample = SAMPLE_LIMIT - 1;
    } else if (sample < -SAMPLE_LIMIT) {
        sample = -SAMPLE_LIMIT;
    }
    return (int32_t)sample * SAMPLE_SCALE;
}

static void vorbis_take(aka_vbs_codec_t *codec, int32_t *stereo, uint32_t count)
{
    vorbis_t *vorbis = (vorbis_t *)codec;
    ogg_int32_t **pcm = NULL;
    if (vorbis_synthesis_pcmout(&vorbis->dsp, &pcm) <= 0) {
        return;
    }
    if (stereo != NULL) {
        const ogg_int32_t *left = pcm[0];
        const ogg_int32_t *right = pcm[vorbis->info.channels > 1 ? 1 : 0];
        for (uint32_t i = 0; i < count; i++) {
            stereo[2 * i] = to_left_aligned(left[i]);
            stereo[2 * i + 1] = to_left_aligned(right[i]);
        }
    }
    vorbis_synthesis_read(&vorbis->dsp, (int)count);
}

static esp_err_t synthesize(vorbis_t *vorbis, const void *argument)
{
    ogg_packet packet = *(const ogg_packet *)argument;
    if (vorbis_synthesis(&vorbis->block, &packet) != 0
        || vorbis_synthesis_blockin(&vorbis->dsp, &vorbis->block) != 0) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t vorbis_decode(aka_vbs_codec_t *codec, const uint8_t *data, size_t len)
{
    vorbis_t *vorbis = (vorbis_t *)codec;
    if (vorbis->broken) {
        return ESP_ERR_NO_MEM;
    }
    // Tremor takes no block while there is output left of the one before.
    vorbis_take(codec, NULL, vorbis_available(codec));
    if (len == 0) {
        return ESP_OK; // allowed, and silent
    }
    ogg_packet packet = packet_of(data, len);
    packet.packetno = vorbis->packet_number++;
    const esp_err_t err = in_arena(vorbis, synthesize, &packet);
    vorbis->broken = err == ESP_ERR_NO_MEM;
    return err;
}

static uint32_t vorbis_measure(aka_vbs_codec_t *codec, const uint8_t *data, size_t len,
                               uint32_t *carry)
{
    vorbis_t *vorbis = (vorbis_t *)codec;
    ogg_packet packet = packet_of(data, len);
    const long block = len > 0 ? vorbis_packet_blocksize(&vorbis->info, &packet) : 0;
    if (block <= 0) {
        return 0;
    }
    // A block overlaps the one before by a quarter of each.
    const uint32_t frames = *carry > 0 ? (*carry + (uint32_t)block) / 4 : 0;
    *carry = (uint32_t)block;
    return frames;
}

static void vorbis_reset(aka_vbs_codec_t *codec)
{
    vorbis_synthesis_restart(&((vorbis_t *)codec)->dsp);
}

static void vorbis_close(aka_vbs_codec_t *codec)
{
    vorbis_t *vorbis = (vorbis_t *)codec;
    aka_vbs_arena_release(&vorbis->arena);
    heap_caps_free(vorbis);
}

static const struct aka_vbs_codec_ops ops = {.decode = vorbis_decode,
                                             .available = vorbis_available,
                                             .take = vorbis_take,
                                             .measure = vorbis_measure,
                                             .reset = vorbis_reset,
                                             .close = vorbis_close};

esp_err_t aka_vbs_vorbis_open(const aka_vbs_setup_t *setup, aka_vbs_codec_t **out)
{
    if (heap_caps_get_free_size(MALLOC_CAP_DEFAULT) < FREE_BYTES_MIN) {
        return ESP_ERR_NO_MEM;
    }
    vorbis_t *vorbis = aka_vbs_zalloc(sizeof(*vorbis));
    if (vorbis == NULL) {
        return ESP_ERR_NO_MEM;
    }
    vorbis->base.ops = &ops;
    const esp_err_t err = in_arena(vorbis, set_up_in_arena, setup);
    if (err != ESP_OK) {
        vorbis_close(&vorbis->base);
        return err;
    }
    const codec_setup_info *codec_setup = vorbis->info.codec_setup;
    vorbis->base.sample_rate = (uint32_t)vorbis->info.rate;
    vorbis->base.bit_depth = BIT_DEPTH;
    vorbis->base.preroll = (uint32_t)codec_setup->blocksizes[1];
    // Two blocks overlap by a quarter of each, so by quarters of the short one.
    vorbis->base.grid = (uint32_t)codec_setup->blocksizes[0] / 4;
    if (vorbis->info.channels > AKA_VBS_OUT_CHANNELS) {
        ESP_LOGW(AKA_VBS_TAG, "warn downmix channels=%d", vorbis->info.channels);
    }
    *out = &vorbis->base;
    return ESP_OK;
}
