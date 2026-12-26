// A Vorbis or Opus stream in Ogg. Granule positions count the frames behind the
// last packet that ends on a page; they say where a stream starts, where it ends
// and where a seek lands. Plain C, tested on the host.
#include <string.h>

#include "aka_vbs_ogg.h"
#include "aka_vbs_priv.h"
#include "aka_vbs_track.h"
#include "esp_log.h"

#define VORBIS_ID "\x01vorbis"
#define VORBIS_SETUP "\x05vorbis"
#define VORBIS_MAGIC_BYTES 7
#define OPUS_ID "OpusHead"
#define OPUS_ID_BYTES 8
#define HEAD_BYTES_MAX 276 // OpusHead with 255 channels
#define TAIL_BYTES (128 * 1024)

typedef struct {
    aka_vbs_track_t base;
    aka_vbs_ogg_t ogg;
    aka_vbs_ogg_mark_t data; // the first audio packet
    int64_t offset;          // granule position of position 0
    aka_vbs_format_t format;
    uint8_t head[HEAD_BYTES_MAX];
    size_t head_len;
    bool chain_checked;
    aka_vbs_ogg_walk_t walk; // how far the stream is known to be one
} ogg_track_t;

// Whether this first packet of a stream is one we decode.
static bool choose(ogg_track_t *track, const uint8_t *data, size_t len)
{
    if (len >= VORBIS_MAGIC_BYTES && memcmp(data, VORBIS_ID, VORBIS_MAGIC_BYTES) == 0) {
        track->format = AKA_VBS_VORBIS;
    } else if (len >= OPUS_ID_BYTES && memcmp(data, OPUS_ID, OPUS_ID_BYTES) == 0) {
        track->format = AKA_VBS_OPUS;
    } else {
        return false;
    }
    if (len > HEAD_BYTES_MAX) {
        return false;
    }
    memcpy(track->head, data, len);
    track->head_len = len;
    return true;
}

typedef struct {
    ogg_track_t *track;
    bool first;
} choice_t;

static void choose_first(void *context, const uint8_t *data, size_t len)
{
    choice_t *choice = context;
    if (choice->first && !choice->track->ogg.chosen && choose(choice->track, data, len)) {
        choice->track->ogg.chosen = true;
    }
    choice->first = false;
}

// The streams of a file all begin before any of them goes on, each with a page
// of its own. Picks the first that can be decoded.
static esp_err_t find_stream(ogg_track_t *track)
{
    aka_vbs_ogg_t *ogg = &track->ogg;
    for (;;) {
        const esp_err_t err = aka_vbs_ogg_load(ogg);
        if (err == ESP_ERR_NOT_FOUND) {
            return ogg->chosen ? ESP_ERR_INVALID_SIZE : ESP_ERR_NOT_SUPPORTED;
        }
        if (err != ESP_OK) {
            return err;
        }
        if ((ogg->flags & AKA_VBS_OGG_BOS) == 0) {
            break;
        }
        if (!ogg->chosen) {
            choice_t choice = {.track = track, .first = true};
            aka_vbs_ogg_page_packets(ogg, choose_first, &choice);
            if (ogg->chosen) {
                ogg->stream = ogg->serial;
                ogg->next_sequence = ogg->sequence + 1;
            }
        }
        ogg->loaded = false; // the first packet is all such a page holds
    }
    if (!ogg->chosen) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (ogg->serial != ogg->stream) {
        ogg->loaded = false;
    } else if (ogg->sequence != ogg->next_sequence) {
        return ESP_FAIL;
    } else {
        ogg->next_sequence++;
    }
    ogg->counting = true;
    return ESP_OK;
}

// A header packet: they follow the identification, and none may be missing.
static esp_err_t header_packet(ogg_track_t *track, bool keep, aka_vbs_ogg_packet_t *packet)
{
    const esp_err_t err = aka_vbs_ogg_packet(&track->ogg, keep, packet);
    if (err != ESP_OK) {
        return err;
    }
    return packet->end ? ESP_ERR_INVALID_SIZE : ESP_OK;
}

// The comment header is passed over; Vorbis has its setup header behind it.
static esp_err_t open_codec(ogg_track_t *track)
{
    aka_vbs_ogg_packet_t packet;
    esp_err_t err = header_packet(track, false, &packet);
    if (err != ESP_OK) {
        return err;
    }
    aka_vbs_setup_t setup = {
        .format = track->format, .head = track->head, .head_len = track->head_len};
    if (track->format == AKA_VBS_VORBIS) {
        err = header_packet(track, true, &packet);
        if (err != ESP_OK) {
            return err;
        }
        if (packet.len < VORBIS_MAGIC_BYTES
            || memcmp(packet.data, VORBIS_SETUP, VORBIS_MAGIC_BYTES) != 0) {
            return ESP_FAIL;
        }
        setup.setup = packet.data;
        setup.setup_len = packet.len;
    }
    return aka_vbs_codec_open(&setup, &track->base.codec);
}

typedef struct {
    aka_vbs_codec_t *codec;
    uint32_t carry;
    int64_t frames;
} tally_t;

static void tally(void *context, const uint8_t *data, size_t len)
{
    tally_t *count = context;
    count->frames += count->codec->ops->measure(count->codec, data, len, &count->carry);
}

// Where the first audio packet is, and what the first granule position says
// about the start: a stream may begin behind 0, or before it, which drops frames.
static esp_err_t find_start(ogg_track_t *track)
{
    aka_vbs_ogg_t *ogg = &track->ogg;
    const esp_err_t err = aka_vbs_ogg_fill(ogg);
    if (err != ESP_OK) {
        return err;
    }
    track->data = aka_vbs_ogg_mark(ogg);
    tally_t count = {.codec = track->base.codec};
    aka_vbs_ogg_page_packets(ogg, tally, &count);
    if (ogg->loaded && ogg->granule >= 0 && count.frames > 0) {
        const int64_t start = ogg->granule - count.frames;
        if (start > 0) {
            track->offset = start;
        } else if (!aka_vbs_ogg_page_is_last(ogg)) {
            // On the last page a low position cuts the end instead.
            track->base.start = start;
        }
    }
    return ESP_OK;
}

// The length, from the last page of the file.
static esp_err_t measure_length(ogg_track_t *track)
{
    aka_src_t *src = track->ogg.src;
    const int64_t size = src->size(src);
    if (!src->seekable || size < 0) {
        return ESP_OK;
    }
    uint64_t from = size > TAIL_BYTES ? (uint64_t)size - TAIL_BYTES : 0;
    if (from < track->data.offset) {
        from = track->data.offset;
    }
    aka_vbs_ogg_found_t found;
    int64_t granule = 0;
    esp_err_t err = ESP_OK;
    while ((err = aka_vbs_ogg_find(&track->ogg, from, (uint64_t)size, &found)) == ESP_OK) {
        granule = found.granule;
        from = found.after.offset;
        if (found.last) {
            break;
        }
    }
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        return err;
    }
    // Not exact: behind a chained stream that numbers its pages like ours, this
    // is the length of the other one.
    if (granule > track->offset) {
        track->base.total_frames = (uint64_t)(granule - track->offset);
    }
    return aka_vbs_ogg_return(&track->ogg, &track->data);
}

// Another stream chained behind this one is not played; say so.
static void check_chain(ogg_track_t *track)
{
    if (!track->chain_checked && aka_vbs_ogg_load(&track->ogg) == ESP_OK
        && (track->ogg.flags & AKA_VBS_OGG_BOS) != 0) {
        ESP_LOGW(AKA_VBS_TAG, "warn chained stream not played");
    }
    track->chain_checked = true;
    track->ogg.loaded = false;
}

static esp_err_t ogg_track_next(aka_vbs_track_t *base, aka_vbs_packet_t *packet)
{
    ogg_track_t *track = (ogg_track_t *)base;
    aka_vbs_ogg_packet_t from;
    const esp_err_t err = aka_vbs_ogg_packet(&track->ogg, true, &from);
    if (err != ESP_OK) {
        return err;
    }
    *packet = (aka_vbs_packet_t){
        .data = from.data,
        .len = from.len,
        .end = from.end,
        .position = AKA_VBS_NO_POSITION,
        .end_position = from.granule >= 0 ? from.granule - track->offset : AKA_VBS_NO_POSITION,
        .last = from.last,
    };
    if (from.end) {
        check_chain(track);
    }
    return ESP_OK;
}

// The last page before granule position `limit`, found by halving the file.
static esp_err_t bisect(ogg_track_t *track, int64_t limit, aka_vbs_ogg_found_t *best,
                        bool *have)
{
    aka_src_t *src = track->ogg.src;
    uint64_t low = track->data.offset;
    const uint64_t size = (uint64_t)src->size(src);
    uint64_t high = track->walk.end < size ? track->walk.end : size;
    *have = false;
    while (low < high) {
        const uint64_t middle = low + (high - low) / 2;
        aka_vbs_ogg_found_t found;
        const esp_err_t err = aka_vbs_ogg_find(&track->ogg, middle, high, &found);
        if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
            return err;
        }
        if (err == ESP_OK && found.granule < limit && !found.last) {
            *best = found;
            *have = true;
            low = found.after.offset;
        } else {
            high = middle;
        }
    }
    return ESP_OK;
}

// The last page of our stream before granule position `limit`. Halving can land
// in a stream chained behind it; walking there from the start tells.
static esp_err_t find_page(ogg_track_t *track, int64_t limit, aka_vbs_ogg_found_t *found,
                           bool *have)
{
    for (;;) {
        const uint64_t end = track->walk.end;
        esp_err_t err = bisect(track, limit, found, have);
        if (err != ESP_OK || !*have) {
            return err;
        }
        err = aka_vbs_ogg_walk(&track->ogg, &track->walk, found->after.offset);
        if (err != ESP_OK || found->after.offset <= track->walk.end) {
            return err;
        }
        if (track->walk.end == end) {
            return ESP_FAIL; // cannot happen: the halving stays before the end
        }
        track->base.total_frames = track->walk.granule > track->offset
                                       ? (uint64_t)(track->walk.granule - track->offset)
                                       : 0;
    }
}

// Decodes nothing, but reads on from a page to the next granule position: what
// is before it, less the frames of the packets on the way, is where those start.
// *start stays AKA_VBS_NO_POSITION where the position cannot be used.
static esp_err_t measure_from(ogg_track_t *track, const aka_vbs_ogg_mark_t *mark,
                              int64_t *start)
{
    *start = AKA_VBS_NO_POSITION;
    esp_err_t err = aka_vbs_ogg_return(&track->ogg, mark);
    tally_t count = {.codec = track->base.codec};
    aka_vbs_ogg_packet_t packet = {.granule = -1};
    while (err == ESP_OK && packet.granule < 0) {
        err = aka_vbs_ogg_packet(&track->ogg, true, &packet);
        if (err != ESP_OK || packet.end) {
            return err;
        }
        tally(&count, packet.data, packet.len);
    }
    // On the last page the granule position may cut off the end.
    if (err == ESP_OK && !packet.last) {
        *start = packet.granule - count.frames - track->offset;
    }
    return err;
}

static esp_err_t ogg_track_seek(aka_vbs_track_t *base, int64_t aim, int64_t *position)
{
    ogg_track_t *track = (ogg_track_t *)base;
    int64_t limit = aim + track->offset;
    track->ogg.wasted = 0;
    while (aim > 0) {
        aka_vbs_ogg_found_t found;
        bool have = false;
        esp_err_t err = find_page(track, limit, &found, &have);
        if (err != ESP_OK) {
            return err;
        }
        if (!have) {
            break;
        }
        int64_t start = 0;
        err = measure_from(track, &found.after, &start);
        if (err != ESP_OK) {
            return err;
        }
        if (start != AKA_VBS_NO_POSITION && start <= aim) {
            *position = start;
            return aka_vbs_ogg_return(&track->ogg, &found.after);
        }
        limit = found.granule; // one page further back
    }
    *position = track->base.start;
    return aka_vbs_ogg_return(&track->ogg, &track->data);
}

static void ogg_track_close(aka_vbs_track_t *base)
{
    ogg_track_t *track = (ogg_track_t *)base;
    if (track->base.codec != NULL) {
        track->base.codec->ops->close(track->base.codec);
    }
    aka_vbs_ogg_free_buffers(&track->ogg);
    heap_caps_free(track);
}

static const struct aka_vbs_track_ops ops = {
    .next = ogg_track_next, .seek = ogg_track_seek, .close = ogg_track_close};

esp_err_t aka_vbs_ogg_track_open(aka_src_t *src, aka_vbs_track_t **out)
{
    ogg_track_t *track = aka_vbs_zalloc(sizeof(*track));
    if (track == NULL) {
        return ESP_ERR_NO_MEM;
    }
    track->base.ops = &ops;
    esp_err_t err = aka_vbs_ogg_init(&track->ogg, src);
    if (err == ESP_OK) {
        err = find_stream(track);
    }
    if (err == ESP_OK) {
        err = open_codec(track);
    }
    if (err == ESP_OK) {
        err = find_start(track);
    }
    if (err == ESP_OK) {
        track->walk = (aka_vbs_ogg_walk_t){
            .at = track->data.offset, .end = UINT64_MAX, .sequence = -1};
        err = measure_length(track);
    }
    if (err != ESP_OK) {
        ogg_track_close(&track->base);
        return err;
    }
    *out = &track->base;
    return ESP_OK;
}
