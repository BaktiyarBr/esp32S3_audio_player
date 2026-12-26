// The aka_codec decoder for AAC and Apple Lossless, in MP4 or as ADTS. Frames
// come out as they are encoded: the encoder's delay and padding are reported in
// the info for the player to trim. Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_aac_priv.h"
#include "aka_alac.h"
#include "aka_codec.h"
#include "aka_faad.h"
#include "aka_streams.h"
#include "esp_log.h"

#define AAC_FRAMES 1024
// What lossy sources are conventionally played at.
#define AAC_BIT_DEPTH 16
#define OUTPUT_CHANNELS 2 // a mono file is duplicated

typedef struct {
    aka_packets_t *packets;
    aka_faad_t *faad; // for AAC; else NULL
    aka_alac_t *alac; // for ALAC; else NULL
    int32_t *pcm;     // the last packet's frames
    size_t pcm_frames;
    size_t pcm_used;
    aka_codec_info_t info;
    uint32_t packet_frames; // of a full packet
    uint64_t packet_count;  // 0 if unknown (ADTS)
    esp_err_t pending;      // what ended the stream, once pcm is used up
    bool ended;
} decoder_t;

// A copy of one of the first packets, which may have to be decoded twice.
typedef struct {
    uint8_t *data; // NULL at the end of the track
    size_t len;
} held_t;

static bool is_mp4(const uint8_t *head, size_t len)
{
    return len >= AKA_HEAD_BYTES && memcmp(head + 4, "ftyp", 4) == 0;
}

static bool aac_probe(const uint8_t *head, size_t len)
{
    return is_mp4(head, len) || aka_adts_probe(head, len);
}

static esp_err_t hold_packet(aka_packets_t *packets, held_t *held)
{
    *held = (held_t){0};
    uint8_t *data = NULL;
    size_t len = 0;
    esp_err_t err = packets->next(packets, &data, &len);
    if (err != ESP_OK || len == 0) {
        return err;
    }
    uint8_t *copy = aka_aac_alloc(len + AKA_PACKET_PADDING);
    if (copy == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memcpy(copy, data, len + AKA_PACKET_PADDING);
    *held = (held_t){.data = copy, .len = len};
    return ESP_OK;
}

// Opens FAAD2 and decodes the first two packets, the second into pcm.
static esp_err_t start_faad(decoder_t *decoder, uint8_t *config, size_t config_len, bool adts,
                            bool implicit_sbr, const held_t first[2])
{
    aka_faad_close(decoder->faad);
    decoder->faad = NULL;
    decoder->pcm_frames = 0;
    esp_err_t err = aka_faad_open(config, config_len, adts, implicit_sbr, &decoder->faad);
    for (int i = 0; i < 2 && err == ESP_OK && first[i].data != NULL; i++) {
        err = aka_faad_decode(decoder->faad, first[i].data, first[i].len, decoder->pcm,
                              &decoder->pcm_frames);
    }
    return err;
}

// Everything FAAD2 allocates, it allocates here. The first frames also tell the
// output rate: whether there is SBR is often only known from them.
static esp_err_t open_aac(decoder_t *decoder, const aka_mp4_track_t *track)
{
    decoder->pcm = aka_aac_alloc(AKA_FAAD_FRAMES_MAX * OUTPUT_CHANNELS * sizeof(int32_t));
    if (decoder->pcm == NULL) {
        return ESP_ERR_NO_MEM;
    }
    held_t first[2] = {{0}};
    esp_err_t err = hold_packet(decoder->packets, &first[0]);
    if (err == ESP_OK && first[0].data == NULL) {
        err = ESP_ERR_INVALID_SIZE;
    }
    if (err == ESP_OK) {
        // The second may already be cut off; what there is still plays.
        decoder->pending = hold_packet(decoder->packets, &first[1]);
        // FAAD2 takes the config or, for ADTS, the first frame; it does not write.
        const bool adts = track == NULL;
        uint8_t *config = adts ? first[0].data : (uint8_t *)track->config;
        const size_t config_len = adts ? first[0].len : track->config_len;
        err = start_faad(decoder, config, config_len, adts, true, first);
        // A low rate without SBR after all: play it at its own rate.
        if (err == ESP_OK && aka_faad_format(decoder->faad)->upsampled) {
            err = start_faad(decoder, config, config_len, adts, false, first);
        }
    }
    heap_caps_free(first[0].data);
    heap_caps_free(first[1].data);
    if (err != ESP_OK) {
        return err;
    }
    const aka_faad_format_t *format = aka_faad_format(decoder->faad);
    if (format->channels > OUTPUT_CHANNELS) {
        ESP_LOGW(AKA_AAC_TAG, "warn downmix");
    }
    decoder->info.sample_rate = format->sample_rate;
    decoder->info.bit_depth = AAC_BIT_DEPTH;
    decoder->packet_frames = decoder->pcm_frames > 0 ? (uint32_t)decoder->pcm_frames
                                                     : AAC_FRAMES * (format->sbr ? 2 : 1);
    return ESP_OK;
}

static esp_err_t open_alac(decoder_t *decoder, const aka_mp4_track_t *track)
{
    aka_alac_config_t config;
    esp_err_t err = aka_alac_config(track->config, track->config_len, &config);
    if (err != ESP_OK) {
        return err;
    }
    decoder->pcm = aka_aac_alloc((size_t)config.frame_length * OUTPUT_CHANNELS * sizeof(int32_t));
    if (decoder->pcm == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (config.channels > OUTPUT_CHANNELS) {
        ESP_LOGW(AKA_AAC_TAG, "warn downmix");
    }
    decoder->info.sample_rate = config.sample_rate;
    decoder->info.bit_depth = config.bit_depth;
    decoder->packet_frames = config.frame_length;
    return aka_alac_create(&config, &decoder->alac);
}

// `value` units of 1/timescale s as frames, limited to 32 bits.
static uint64_t to_frames(uint64_t value, uint32_t rate, uint32_t timescale)
{
    if (timescale == 0) {
        return 0;
    }
    const uint64_t limited = value > UINT32_MAX ? UINT32_MAX : value;
    return limited * rate / timescale;
}

// The length, and from the edit list what the encoder added at both ends.
static void measure_track(decoder_t *decoder, const aka_mp4_track_t *track)
{
    aka_codec_info_t *info = &decoder->info;
    decoder->packet_count = track->sample_count;
    // FAAD2 gives nothing for the first packet, which is delay already gone.
    const uint32_t dropped = decoder->faad != NULL ? decoder->packet_frames : 0;
    info->total_frames = decoder->faad != NULL
                             ? (uint64_t)(track->sample_count - 1) * decoder->packet_frames
                             : to_frames(aka_aac_mp4_duration(track), info->sample_rate,
                                         track->media_timescale);
    if (!track->has_edit) {
        return;
    }
    const uint64_t skip = to_frames(track->edit_media_time, info->sample_rate,
                                    track->media_timescale);
    const uint64_t play = to_frames(track->edit_duration, info->sample_rate,
                                    track->movie_timescale);
    const uint64_t delay = skip > dropped ? skip - dropped : 0;
    if (delay <= UINT32_MAX) {
        info->encoder_delay = (uint32_t)delay;
    }
    if (play > 0 && info->total_frames > delay + play
        && info->total_frames - delay - play <= UINT32_MAX) {
        info->encoder_padding = (uint32_t)(info->total_frames - delay - play);
    }
}

static esp_err_t open_mp4(decoder_t *decoder, aka_src_t *src, const uint8_t *head)
{
    aka_mp4_track_t track;
    esp_err_t err = aka_aac_mp4_packets_open(src, head, &decoder->packets, &track);
    if (err != ESP_OK) {
        return err;
    }
    if (track.codec == AKA_MP4_ALAC) {
        err = open_alac(decoder, &track);
    } else {
        err = open_aac(decoder, &track);
    }
    if (err == ESP_OK) {
        measure_track(decoder, &track);
    }
    return err;
}

static esp_err_t open_stream(decoder_t *decoder, aka_src_t *src)
{
    uint8_t head[AKA_HEAD_BYTES];
    size_t got = 0;
    esp_err_t err = aka_src_read_full(src, head, sizeof(head), &got);
    if (err != ESP_OK || got < sizeof(head)) {
        return err != ESP_OK ? err : ESP_ERR_INVALID_SIZE;
    }
    if (is_mp4(head, got)) {
        return open_mp4(decoder, src, head);
    }
    if (!aka_adts_probe(head, got)) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    err = aka_adts_packets_open(src, head, &decoder->packets);
    return err != ESP_OK ? err : open_aac(decoder, NULL);
}

static void aac_close(void *state)
{
    decoder_t *decoder = state;
    aka_faad_close(decoder->faad);
    aka_alac_destroy(decoder->alac);
    if (decoder->packets != NULL) {
        decoder->packets->close(decoder->packets);
    }
    heap_caps_free(decoder->pcm);
    heap_caps_free(decoder);
}

static esp_err_t aac_open(aka_src_t *src, void **state)
{
    decoder_t *decoder = aka_aac_alloc(sizeof(*decoder));
    if (decoder == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *decoder = (decoder_t){0};
    esp_err_t err = open_stream(decoder, src);
    if (err != ESP_OK) {
        aac_close(decoder);
        return err;
    }
    *state = decoder;
    return ESP_OK;
}

static esp_err_t aac_info(void *state, aka_codec_info_t *info)
{
    const decoder_t *decoder = state;
    *info = decoder->info;
    info->channels = OUTPUT_CHANNELS;
    return ESP_OK;
}

// The next packet's frames into pcm; sets `ended` at the end of the track.
static esp_err_t decode_packet(decoder_t *decoder)
{
    uint8_t *data = NULL;
    size_t len = 0;
    decoder->pcm_frames = 0;
    decoder->pcm_used = 0;
    esp_err_t err = decoder->packets->next(decoder->packets, &data, &len);
    if (err != ESP_OK) {
        return err;
    }
    if (len == 0) {
        decoder->ended = true;
        return ESP_OK;
    }
    return decoder->faad != NULL
               ? aka_faad_decode(decoder->faad, data, len, decoder->pcm, &decoder->pcm_frames)
               : aka_alac_decode(decoder->alac, data, len, decoder->pcm, &decoder->pcm_frames);
}

static esp_err_t aac_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    decoder_t *decoder = state;
    *got = 0;
    while (*got < max_frames) {
        const size_t ready = decoder->pcm_frames - decoder->pcm_used;
        if (ready > 0) {
            const size_t count = ready < max_frames - *got ? ready : max_frames - *got;
            memcpy(frames + *got * OUTPUT_CHANNELS,
                   decoder->pcm + decoder->pcm_used * OUTPUT_CHANNELS,
                   count * OUTPUT_CHANNELS * sizeof(*frames));
            decoder->pcm_used += count;
            *got += count;
        } else if (decoder->pending != ESP_OK) {
            return decoder->pending;
        } else if (decoder->ended) {
            break;
        } else {
            decoder->pending = decode_packet(decoder);
        }
    }
    return ESP_OK;
}

// AAC: a packet's frames overlap the one before, which is decoded and thrown
// away. The output of packet p + 1 starts at frame p * packet_frames.
static esp_err_t seek_aac(decoder_t *decoder, uint64_t frame, uint64_t *got)
{
    uint64_t preroll = frame / decoder->packet_frames;
    if (decoder->packet_count > 0 && preroll >= decoder->packet_count) {
        preroll = decoder->packet_count - 1;
    }
    uint64_t reached = 0;
    esp_err_t err = decoder->packets->seek(decoder->packets, preroll, &reached);
    if (err != ESP_OK) {
        return err;
    }
    aka_faad_reset(decoder->faad);
    decoder->ended = false;
    decoder->pending = decode_packet(decoder);
    // Past the end of a stream of unknown length there was nothing to decode.
    const uint64_t output_start = decoder->ended && reached > 0 ? reached - 1 : reached;
    decoder->pcm_frames = 0;
    *got = output_start * decoder->packet_frames;
    return ESP_OK;
}

// ALAC is lossless, so the seek lands on the frame asked for: the packet that
// holds it is decoded and what comes before the frame is not played.
static esp_err_t seek_alac(decoder_t *decoder, uint64_t frame, uint64_t *got)
{
    const uint64_t total = decoder->info.total_frames;
    const uint64_t target = total > 0 && frame > total ? total : frame;
    uint64_t reached = 0;
    esp_err_t err = decoder->packets->seek(decoder->packets, target / decoder->packet_frames,
                                           &reached);
    if (err != ESP_OK) {
        return err;
    }
    decoder->ended = false;
    decoder->pending = decode_packet(decoder);
    const uint64_t start = reached * decoder->packet_frames;
    const uint64_t before = target > start ? target - start : 0;
    decoder->pcm_used = before < decoder->pcm_frames ? (size_t)before : decoder->pcm_frames;
    const uint64_t landed = start + decoder->pcm_used;
    *got = total > 0 && landed > total ? total : landed;
    return ESP_OK;
}

static esp_err_t aac_seek(void *state, uint64_t frame, uint64_t *got)
{
    decoder_t *decoder = state;
    return decoder->faad != NULL ? seek_aac(decoder, frame, got) : seek_alac(decoder, frame, got);
}

static const struct aka_decoder_ops aac_ops = {
    .open = aac_open, .info = aac_info, .read = aac_read,
    .seek = aac_seek, .close = aac_close};

AKA_DECODER(aac, "m4a mp4 m4b aac", "audio/mp4 audio/aac", aac_probe, &aac_ops);
