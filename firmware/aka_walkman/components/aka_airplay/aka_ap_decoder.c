// Upstream's audio_decoder.h with the player's own decoders (ticket 011) instead
// of Espressif's closed codec library: ALAC, AAC-LC and plain PCM. Anything else logs
// `airplay: unsupported` and stays silent. Plain C, tested on the host.
//
// The receiver calls one decoder from one task at a time.
#include <string.h>

#include "aka_aac_priv.h" // AKA_PACKET_PADDING
#include "aka_alac.h"
#include "aka_ap_glue.h"
#include "aka_faad.h"
#include "alac_magic_cookie.h"
#include "audio_decoder.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define TAG "airplay"
#define ADTS_BYTES 7
#define ADTS_CRC_BYTES 2
#define ASC_BYTES 2
#define AAC_LC 2
#define AAC_FRAMES 1024
// A decoder that fails this often in a row is opened again.
#define ERRORS_REOPEN 8

typedef enum { KIND_NONE, KIND_PCM, KIND_ALAC, KIND_AAC } kind_t;

struct audio_decoder {
    kind_t kind;
    unsigned channels; // of the output: the stream's, 1 or 2
    int sample_rate;
    aka_alac_t *alac;
    size_t alac_frames; // the longest packet
    aka_faad_t *faad;
    int32_t *stereo;    // what ALAC or FAAD2 writes
    size_t stereo_frames;
    uint8_t *packet;    // the input, with the zero bytes the bit readers need
    size_t packet_bytes;
    unsigned errors;    // in a row
};

static void *alloc(size_t size)
{
    return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
}

static bool is_alac(const char *codec)
{
    return strcmp(codec, "AppleLossless") == 0 || strcmp(codec, "ALAC") == 0;
}

// AAC-ELD has short frames; FAAD2 does not decode it.
static bool is_aac_lc(const audio_format_t *format)
{
    const char *codec = format->codec;
    const bool aac = strcmp(codec, "AAC") == 0 || strstr(codec, "mpeg4-generic") != NULL
                     || strstr(codec, "MPEG4-GENERIC") != NULL;
    return aac && (format->frame_size == 0 || format->frame_size == AAC_FRAMES);
}

static bool open_alac(audio_decoder_t *decoder, const audio_format_t *format)
{
    uint8_t cookie[ALAC_MAGIC_COOKIE_SIZE];
    build_alac_magic_cookie(cookie, format);
    aka_alac_config_t config;
    if (aka_alac_config(cookie, sizeof(cookie), &config) != ESP_OK
        || aka_alac_create(&config, &decoder->alac) != ESP_OK) {
        return false;
    }
    decoder->alac_frames = config.frame_length;
    decoder->stereo_frames = config.frame_length;
    return true;
}

static unsigned frequency_index(int rate)
{
    static const int RATES[] = {96000, 88200, 64000, 48000, 44100, 32000,
                                24000, 22050, 16000, 12000, 11025, 8000};
    for (unsigned i = 0; i < sizeof(RATES) / sizeof(RATES[0]); i++) {
        if (RATES[i] == rate) {
            return i;
        }
    }
    return 4; // 44.1 kHz, what AirPlay sends
}

// From the AudioSpecificConfig: AirPlay's AAC packets have no headers.
static bool open_aac(audio_decoder_t *decoder)
{
    const unsigned index = frequency_index(decoder->sample_rate);
    uint8_t config[ASC_BYTES] = {
        (uint8_t)(AAC_LC << 3 | index >> 1),
        (uint8_t)((index & 1) << 7 | decoder->channels << 3),
    };
    decoder->stereo_frames = AKA_FAAD_FRAMES_MAX;
    return aka_faad_open(config, sizeof(config), false, false, &decoder->faad) == ESP_OK;
}

static bool open_codec(audio_decoder_t *decoder, const audio_format_t *format)
{
    if (is_alac(format->codec)) {
        decoder->kind = KIND_ALAC;
        return open_alac(decoder, format);
    }
    if (is_aac_lc(format)) {
        decoder->kind = KIND_AAC;
        return open_aac(decoder);
    }
    if (strcmp(format->codec, "L16") == 0 || strcmp(format->codec, "PCM") == 0) {
        decoder->kind = KIND_PCM;
        return true;
    }
    return false;
}

audio_decoder_t *audio_decoder_create(const audio_decoder_config_t *config)
{
    if (config == NULL) {
        return NULL;
    }
    const audio_format_t *format = &config->format;
    audio_decoder_t *decoder = alloc(sizeof(*decoder));
    if (decoder == NULL) {
        return NULL;
    }
    *decoder = (audio_decoder_t){
        .channels = format->channels == 1 ? 1 : 2,
        .sample_rate = format->sample_rate,
    };
    bool opened = open_codec(decoder, format);
    if (opened && decoder->stereo_frames > 0) {
        decoder->stereo = alloc(decoder->stereo_frames * 2 * sizeof(int32_t));
        opened = decoder->stereo != NULL;
    }
    if (!opened) {
        // A decoder is still returned: the receiver keeps running, silent.
        aka_alac_destroy(decoder->alac);
        aka_faad_close(decoder->faad);
        decoder->alac = NULL;
        decoder->faad = NULL;
        decoder->kind = KIND_NONE;
        aka_airplay_unsupported(format->codec);
    } else {
        ESP_LOGI(TAG, "decoder codec=%s rate=%d channels=%u", format->codec, format->sample_rate,
                 decoder->channels);
    }
    return decoder;
}

void audio_decoder_destroy(audio_decoder_t *decoder)
{
    if (decoder == NULL) {
        return;
    }
    aka_alac_destroy(decoder->alac);
    aka_faad_close(decoder->faad);
    heap_caps_free(decoder->stereo);
    heap_caps_free(decoder->packet);
    heap_caps_free(decoder);
}

// The packet with zeros after it, or NULL without memory.
static uint8_t *padded(audio_decoder_t *decoder, const uint8_t *input, size_t len)
{
    const size_t wanted = len + AKA_PACKET_PADDING;
    if (wanted > decoder->packet_bytes) {
        uint8_t *packet = alloc(wanted);
        if (packet == NULL) {
            return NULL;
        }
        heap_caps_free(decoder->packet);
        decoder->packet = packet;
        decoder->packet_bytes = wanted;
    }
    memcpy(decoder->packet, input, len);
    memset(decoder->packet + len, 0, AKA_PACKET_PADDING);
    return decoder->packet;
}

static size_t adts_length(const uint8_t *data, size_t len)
{
    if (len < ADTS_BYTES || data[0] != 0xff || (data[1] & 0xf0) != 0xf0) {
        return 0;
    }
    const size_t header = (data[1] & 1) != 0 ? ADTS_BYTES : ADTS_BYTES + ADTS_CRC_BYTES;
    return header < len ? header : 0;
}

static esp_err_t decode_aac(audio_decoder_t *decoder, uint8_t *packet, size_t len, size_t *frames)
{
    if (decoder->faad == NULL && !open_aac(decoder)) {
        return ESP_ERR_NO_MEM;
    }
    const size_t header = adts_length(packet, len);
    const esp_err_t err = aka_faad_decode(decoder->faad, packet + header, len - header,
                                          decoder->stereo, frames);
    if (err == ESP_OK && *frames == 0) {
        // The first packet only fills the overlap: its time passes in silence.
        *frames = AAC_FRAMES;
        memset(decoder->stereo, 0, AAC_FRAMES * 2 * sizeof(int32_t));
    }
    return err;
}

static void note_error(audio_decoder_t *decoder)
{
    decoder->errors++;
    if (decoder->errors % ERRORS_REOPEN != 0) {
        return;
    }
    ESP_LOGW(TAG, "decode errors=%u", decoder->errors);
    if (decoder->kind == KIND_AAC) {
        aka_faad_close(decoder->faad);
        decoder->faad = NULL; // opened again by the next packet
    }
}

// Host order from the big-endian samples of L16.
static int decode_pcm(const audio_decoder_t *decoder, const uint8_t *input, size_t len,
                      int16_t *output, size_t capacity)
{
    const size_t whole = len / (decoder->channels * sizeof(int16_t));
    const size_t frames = whole < capacity ? whole : capacity;
    for (size_t i = 0; i < frames * decoder->channels; i++) {
        output[i] = (int16_t)((uint16_t)input[2 * i] << 8 | input[2 * i + 1]);
    }
    return (int)frames;
}

int audio_decoder_decode(audio_decoder_t *decoder, const uint8_t *input, size_t input_len,
                         int16_t *output, size_t output_capacity_samples, audio_decode_info_t *info)
{
    if (decoder == NULL || input == NULL || input_len == 0 || output == NULL
        || output_capacity_samples == 0 || decoder->kind == KIND_NONE) {
        return -1;
    }
    if (info != NULL) {
        info->channels = (int)decoder->channels;
    }
    if (decoder->kind == KIND_PCM) {
        return decode_pcm(decoder, input, input_len, output, output_capacity_samples);
    }
    uint8_t *packet = padded(decoder, input, input_len);
    if (packet == NULL) {
        return -1;
    }
    size_t frames = 0;
    const esp_err_t err = decoder->kind == KIND_ALAC
                              ? aka_alac_decode(decoder->alac, packet, input_len, decoder->stereo,
                                                &frames)
                              : decode_aac(decoder, packet, input_len, &frames);
    if (err != ESP_OK) {
        note_error(decoder);
        return -1;
    }
    decoder->errors = 0;
    if (frames > output_capacity_samples) {
        frames = output_capacity_samples;
    }
    for (size_t i = 0; i < frames; i++) {
        for (unsigned c = 0; c < decoder->channels; c++) {
            output[i * decoder->channels + c] = (int16_t)(decoder->stereo[i * 2 + c] >> 16);
        }
    }
    return (int)frames;
}

bool audio_decoder_is_aac(const audio_decoder_t *decoder)
{
    return decoder != NULL && decoder->kind == KIND_AAC;
}

bool audio_decoder_is_alac(const audio_decoder_t *decoder)
{
    return decoder != NULL && decoder->kind == KIND_ALAC;
}
