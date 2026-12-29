// Opus with libopus (fixed point). The output is always at 48 kHz. Plain C,
// tested on the host.
#include <string.h>

#include "aka_vbs_codec.h"
#include "aka_vbs_priv.h"
#include "esp_log.h"
#include "opus.h"
#include "opus_multistream.h"

#define OUTPUT_RATE 48000
#define BIT_DEPTH 16
#define PACKET_FRAMES_MAX 5760 // 120 ms, the longest packet
// Decoded and dropped after a seek. RFC 7845 asks for 80 ms at least; a steady
// tone takes longer to come out as it would have.
#define PREROLL_FRAMES 9600    // 200 ms
#define SHORTEST_FRAMES 120    // 2.5 ms; every packet is a multiple of it
#define HEAD_MAGIC "OpusHead"
#define HEAD_MAGIC_BYTES 8
#define HEAD_BYTES 19 // up to the channel mapping
#define MAPPING_AT 21 // behind the stream counts
#define FAMILY_SIMPLE 0
#define FAMILY_VORBIS 1
#define FAMILY_DISCRETE 255
#define FAMILY_VORBIS_CHANNELS_MAX 8
#define SILENT_CHANNEL 255
#define SAMPLE_SCALE 65536 // 16 bits, left-aligned in 32

typedef struct {
    aka_vbs_codec_t base;
    OpusDecoder *single;     // mapping family 0: one stream, mono or stereo
    OpusMSDecoder *multiple; // the others
    int16_t *pcm;            // the last packet, stereo
    uint32_t frames;         // in pcm
    uint32_t used;           // of those, handed out
} opus_t;

typedef struct {
    unsigned channels;
    uint32_t pre_skip;
    int gain; // Q7.8 dB
    unsigned family;
    unsigned streams;
    unsigned coupled;
    uint8_t mapping[AKA_VBS_OUT_CHANNELS]; // of the two channels that are played
} opus_head_t;

static esp_err_t parse_head(const uint8_t *data, size_t len, opus_head_t *head)
{
    if (len < HEAD_BYTES || memcmp(data, HEAD_MAGIC, HEAD_MAGIC_BYTES) != 0) {
        return ESP_FAIL;
    }
    if ((data[8] & 0xf0) != 0) {
        return ESP_ERR_NOT_SUPPORTED; // a major version from the future
    }
    *head = (opus_head_t){
        .channels = data[9],
        .pre_skip = (uint32_t)data[10] | (uint32_t)data[11] << 8,
        .gain = (int16_t)((uint16_t)data[16] | (uint16_t)data[17] << 8),
        .family = data[18],
        .streams = 1,
        .coupled = data[9] > 1,
        .mapping = {0, data[9] > 1},
    };
    if (head->channels == 0) {
        return ESP_FAIL;
    }
    if (head->family == FAMILY_SIMPLE) {
        return head->channels <= AKA_VBS_OUT_CHANNELS ? ESP_OK : ESP_FAIL;
    }
    // The ambisonics families would need mixing to be heard.
    if (head->family != FAMILY_VORBIS && head->family != FAMILY_DISCRETE) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (head->family == FAMILY_VORBIS && head->channels > FAMILY_VORBIS_CHANNELS_MAX) {
        return ESP_FAIL;
    }
    if (len < MAPPING_AT + head->channels) {
        return ESP_FAIL;
    }
    head->streams = data[19];
    head->coupled = data[20];
    head->mapping[0] = data[MAPPING_AT];
    head->mapping[1] = data[MAPPING_AT + (head->channels > 1 ? 1 : 0)];
    const unsigned decoded = head->streams + head->coupled;
    for (int i = 0; i < AKA_VBS_OUT_CHANNELS; i++) {
        if (head->mapping[i] >= decoded && head->mapping[i] != SILENT_CHANNEL) {
            return ESP_FAIL;
        }
    }
    return head->streams > 0 && head->coupled <= head->streams && decoded <= SILENT_CHANNEL
               ? ESP_OK
               : ESP_FAIL;
}

// The decoder state goes into PSRAM, which libopus' own create would not do.
static esp_err_t create(opus_t *opus, const opus_head_t *head)
{
    int result = OPUS_OK;
    if (head->family == FAMILY_SIMPLE) {
        opus->single = aka_vbs_alloc((size_t)opus_decoder_get_size(AKA_VBS_OUT_CHANNELS));
        if (opus->single == NULL) {
            return ESP_ERR_NO_MEM;
        }
        result = opus_decoder_init(opus->single, OUTPUT_RATE, AKA_VBS_OUT_CHANNELS);
        if (result == OPUS_OK) {
            result = opus_decoder_ctl(opus->single, OPUS_SET_GAIN(head->gain));
        }
    } else {
        const opus_int32 bytes = opus_multistream_decoder_get_size((int)head->streams,
                                                                   (int)head->coupled);
        if (bytes <= 0) {
            return ESP_FAIL;
        }
        opus->multiple = aka_vbs_alloc((size_t)bytes);
        if (opus->multiple == NULL) {
            return ESP_ERR_NO_MEM;
        }
        result = opus_multistream_decoder_init(opus->multiple, OUTPUT_RATE, AKA_VBS_OUT_CHANNELS,
                                               (int)head->streams, (int)head->coupled,
                                               head->mapping);
        if (result == OPUS_OK) {
            result = opus_multistream_decoder_ctl(opus->multiple, OPUS_SET_GAIN(head->gain));
        }
    }
    return result == OPUS_OK ? ESP_OK : ESP_FAIL;
}

// Frames in a packet, or 0 if it is none.
static uint32_t packet_frames(const uint8_t *data, size_t len)
{
    if (len == 0 || len > INT32_MAX) {
        return 0;
    }
    const int frames = opus_packet_get_nb_samples(data, (opus_int32)len, OUTPUT_RATE);
    return frames > 0 && frames <= PACKET_FRAMES_MAX ? (uint32_t)frames : 0;
}

static esp_err_t opus_codec_decode(aka_vbs_codec_t *codec, const uint8_t *data, size_t len)
{
    opus_t *opus = (opus_t *)codec;
    opus->frames = 0;
    opus->used = 0;
    if (len == 0) {
        return ESP_OK;
    }
    // Asking for exactly what the packet holds keeps libopus' stack use down.
    const int wanted = (int)packet_frames(data, len);
    if (wanted == 0) {
        return ESP_FAIL;
    }
    const int got = opus->single != NULL
                        ? opus_decode(opus->single, data, (opus_int32)len, opus->pcm, wanted, 0)
                        : opus_multistream_decode(opus->multiple, data, (opus_int32)len, opus->pcm,
                                                  wanted, 0);
    if (got < 0) {
        return ESP_FAIL;
    }
    opus->frames = (uint32_t)got;
    return ESP_OK;
}

static uint32_t opus_codec_available(aka_vbs_codec_t *codec)
{
    const opus_t *opus = (const opus_t *)codec;
    return opus->frames - opus->used;
}

static void opus_codec_take(aka_vbs_codec_t *codec, int32_t *stereo, uint32_t count)
{
    opus_t *opus = (opus_t *)codec;
    if (stereo != NULL) {
        const int16_t *from = opus->pcm + (size_t)opus->used * AKA_VBS_OUT_CHANNELS;
        for (size_t i = 0; i < (size_t)count * AKA_VBS_OUT_CHANNELS; i++) {
            stereo[i] = (int32_t)from[i] * SAMPLE_SCALE;
        }
    }
    opus->used += count;
}

static uint32_t opus_codec_measure(aka_vbs_codec_t *codec, const uint8_t *data, size_t len,
                                   uint32_t *carry)
{
    (void)codec;
    (void)carry; // packets stand on their own
    return packet_frames(data, len);
}

static void opus_codec_reset(aka_vbs_codec_t *codec)
{
    opus_t *opus = (opus_t *)codec;
    if (opus->single != NULL) {
        opus_decoder_ctl(opus->single, OPUS_RESET_STATE);
    } else {
        opus_multistream_decoder_ctl(opus->multiple, OPUS_RESET_STATE);
    }
    opus->frames = 0;
    opus->used = 0;
}

static void opus_codec_close(aka_vbs_codec_t *codec)
{
    opus_t *opus = (opus_t *)codec;
    heap_caps_free(opus->single);
    heap_caps_free(opus->multiple);
    heap_caps_free(opus->pcm);
    heap_caps_free(opus);
}

static const struct aka_vbs_codec_ops ops = {.decode = opus_codec_decode,
                                             .available = opus_codec_available,
                                             .take = opus_codec_take,
                                             .measure = opus_codec_measure,
                                             .reset = opus_codec_reset,
                                             .close = opus_codec_close};

esp_err_t aka_vbs_opus_open(const aka_vbs_setup_t *setup, aka_vbs_codec_t **out)
{
    opus_head_t head;
    esp_err_t err = parse_head(setup->head, setup->head_len, &head);
    if (err != ESP_OK) {
        return err;
    }
    opus_t *opus = aka_vbs_zalloc(sizeof(*opus));
    if (opus == NULL) {
        return ESP_ERR_NO_MEM;
    }
    opus->base = (aka_vbs_codec_t){
        .ops = &ops,
        .sample_rate = OUTPUT_RATE,
        .bit_depth = BIT_DEPTH,
        .delay = head.pre_skip,
        .preroll = PREROLL_FRAMES,
        .grid = SHORTEST_FRAMES,
    };
    opus->pcm = aka_vbs_alloc(PACKET_FRAMES_MAX * AKA_VBS_OUT_CHANNELS * sizeof(*opus->pcm));
    err = opus->pcm != NULL ? create(opus, &head) : ESP_ERR_NO_MEM;
    if (err != ESP_OK) {
        opus_codec_close(&opus->base);
        return err;
    }
    if (head.channels > AKA_VBS_OUT_CHANNELS) {
        ESP_LOGW(AKA_VBS_TAG, "warn downmix channels=%u", head.channels);
    }
    *out = &opus->base;
    return ESP_OK;
}
