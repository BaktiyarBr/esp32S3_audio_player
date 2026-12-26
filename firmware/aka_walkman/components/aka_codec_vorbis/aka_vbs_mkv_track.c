// The clusters and blocks of a Matroska file. Sizes are taken at their word only
// inside what holds them. Plain C, tested on the host.
#include <math.h>
#include <string.h>

#include "aka_vbs_mkv.h"
#include "aka_vbs_priv.h"
#include "aka_vbs_track.h"

#define ID_CUES 0x1c53bb6bu
#define ID_TAGS 0x1254c367u
#define ID_CHAPTERS 0x1043a770u
#define ID_ATTACHMENTS 0x1941a469u
#define ID_SEEK_HEAD 0x114d9b74u
#define ID_INFO 0x1549a966u
#define ID_TRACKS 0x1654ae6bu
#define ID_TIMESTAMP 0xe7u
#define ID_SIMPLE_BLOCK 0xa3u
#define ID_BLOCK_GROUP 0xa0u
#define ID_BLOCK 0xa1u
#define ID_DISCARD_PADDING 0x75a2u

#define LACING_MASK 0x06
#define LACING_XIPH 0x02
#define LACING_FIXED 0x04
#define LACING_EBML 0x06
#define FRAMES_MAX 256 // of one block: the count is a byte
#define BLOCK_BYTES_MIN (512 * 1024)
#define BLOCK_BYTES_MAX (3 * 1024 * 1024)
#define BLOCK_HEADER_BYTES 3 // the relative time and the flags
// How far before the position asked for a seek aims: timestamps are rounded and
// lacing gives only one per block.
#define SEEK_MARGIN_NS 500000000.0
// Steps of the timestamps above this cannot say where a packet without a number
// is closely enough; such a track is counted from the start.
#define SCALE_PLACEABLE_NS 1000000
#define NS_PER_S 1000000000.0
#define FRAMES_LIMIT 1e15

typedef struct {
    aka_vbs_track_t base;
    aka_src_t *src;
    aka_vbs_mkv_head_t head;
    bool in_cluster;
    uint64_t cluster_end; // or AKA_VBS_EBML_UNKNOWN
    uint64_t cluster_time;
    bool ended;
    esp_err_t failed; // why nothing more can be read
    uint8_t *block; // the laced frames of the current block
    size_t capacity;
    size_t sizes[FRAMES_MAX];
    unsigned frames; // in the block
    unsigned frame;  // the next one
    size_t at;       // its place in the block
    int64_t block_position;
    uint32_t discard; // from the end of the block's last frame
    uint8_t *joined;  // a frame with the stripped bytes put back
    int64_t first_position; // of the first block, counted from the timestamps
} mkv_track_t;

// Ids that only the segment holds: they end a cluster of unknown size.
static bool is_segment_child(uint32_t id)
{
    return id == AKA_VBS_MKV_CLUSTER || id == ID_CUES || id == ID_TAGS || id == ID_CHAPTERS
           || id == ID_ATTACHMENTS || id == ID_SEEK_HEAD || id == ID_INFO || id == ID_TRACKS
           || id == AKA_VBS_MKV_SEGMENT || id == AKA_VBS_MKV_EBML;
}

// A timestamp as a position, in frames of the codec. A damaged one can be any
// number; it is kept where sums of positions cannot overflow.
static int64_t position_of(const mkv_track_t *track, int64_t ticks)
{
    const double ns = (double)ticks * (double)track->head.scale_ns;
    const double frames = ns * track->base.codec->sample_rate / NS_PER_S;
    return llround(fmin(fmax(frames, -FRAMES_LIMIT), FRAMES_LIMIT));
}

static esp_err_t load(mkv_track_t *track, size_t len)
{
    return aka_vbs_ebml_bytes(track->src, track->block, len);
}

// A size of the EBML lacing, from the block's bytes.
static bool lace_number(const uint8_t *data, size_t len, size_t *at, uint64_t *value,
                        unsigned *bytes)
{
    if (*at >= len || data[*at] == 0) {
        return false;
    }
    *bytes = (unsigned)__builtin_clz(data[*at]) - 23;
    if (*at + *bytes > len) {
        return false;
    }
    *value = data[*at] & (0xffu >> *bytes);
    for (unsigned i = 1; i < *bytes; i++) {
        *value = *value << 8 | data[*at + i];
    }
    *at += *bytes;
    return true;
}

static bool xiph_sizes(mkv_track_t *track, size_t len, size_t *at, size_t *total)
{
    for (unsigned i = 0; i + 1 < track->frames; i++) {
        size_t size = 0;
        uint8_t byte = 255;
        while (byte == 255) {
            if (*at >= len) {
                return false;
            }
            byte = track->block[(*at)++];
            size += byte;
        }
        track->sizes[i] = size;
        *total += size;
    }
    return true;
}

// The first size as it is, the others as signed differences from the one before.
static bool ebml_sizes(mkv_track_t *track, size_t len, size_t *at, size_t *total)
{
    int64_t size = 0;
    for (unsigned i = 0; i + 1 < track->frames; i++) {
        uint64_t value = 0;
        unsigned bytes = 0;
        if (!lace_number(track->block, len, at, &value, &bytes)) {
            return false;
        }
        const int64_t bias = i == 0 ? 0 : ((int64_t)1 << (7 * bytes - 1)) - 1;
        size += (int64_t)value - bias;
        if (size < 0 || size > (int64_t)len) {
            return false;
        }
        track->sizes[i] = (size_t)size;
        *total += (size_t)size;
    }
    return true;
}

// Finds the frames of a loaded block of `len` bytes behind its flags.
static esp_err_t unlace(mkv_track_t *track, uint8_t flags, size_t len)
{
    size_t at = 0;
    size_t total = 0;
    track->frames = 1;
    if ((flags & LACING_MASK) != 0) {
        if (len == 0) {
            return ESP_FAIL;
        }
        track->frames = track->block[at++] + 1u;
    }
    bool good = true;
    if ((flags & LACING_MASK) == LACING_XIPH) {
        good = xiph_sizes(track, len, &at, &total);
    } else if ((flags & LACING_MASK) == LACING_EBML) {
        good = ebml_sizes(track, len, &at, &total);
    } else if ((flags & LACING_MASK) == LACING_FIXED) {
        good = (len - at) % track->frames == 0;
        for (unsigned i = 0; good && i + 1 < track->frames; i++) {
            track->sizes[i] = (len - at) / track->frames;
            total += track->sizes[i];
        }
    }
    if (!good || total > len - at) {
        track->frames = 0;
        return ESP_FAIL;
    }
    track->sizes[track->frames - 1] = len - at - total;
    track->frame = 0;
    track->at = at;
    return ESP_OK;
}

// A Block or SimpleBlock; frames are loaded if it is of our track.
static esp_err_t read_block(mkv_track_t *track, const aka_vbs_element_t *element)
{
    uint64_t number = 0;
    unsigned number_bytes = 0;
    esp_err_t err = aka_vbs_ebml_number(track->src, &number, &number_bytes);
    if (err != ESP_OK || number != track->head.track) {
        return err;
    }
    uint8_t header[BLOCK_HEADER_BYTES];
    err = aka_vbs_ebml_bytes(track->src, header, sizeof(header));
    if (err != ESP_OK) {
        return err;
    }
    const uint64_t body = track->src->tell(track->src);
    if (body > element->end) {
        return ESP_FAIL;
    }
    const uint64_t len = element->end - body;
    if (len > track->capacity) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    err = load(track, (size_t)len);
    if (err != ESP_OK) {
        return err;
    }
    err = unlace(track, header[2], (size_t)len);
    const int16_t relative = (int16_t)aka_vbs_be16(header);
    track->block_position = position_of(track, (int64_t)track->cluster_time + relative);
    return err;
}

// A BlockGroup: its Block, and how much of that is padding.
static esp_err_t read_group(mkv_track_t *track, const aka_vbs_element_t *group)
{
    uint32_t discard = 0; // counts only if the group's block is one of ours
    while (track->src->tell(track->src) < group->end) {
        aka_vbs_element_t child;
        esp_err_t err = aka_vbs_ebml_child(track->src, group->end, &child);
        if (err == ESP_OK && child.id == ID_BLOCK) {
            err = read_block(track, &child);
        } else if (err == ESP_OK && child.id == ID_DISCARD_PADDING) {
            int64_t ns = 0;
            err = aka_vbs_ebml_int(track->src, &child, &ns);
            if (err == ESP_OK && ns > 0 && ns < (int64_t)NS_PER_S) {
                discard = (uint32_t)llround((double)ns * track->base.codec->sample_rate
                                            / NS_PER_S);
            }
        }
        if (err == ESP_OK) {
            err = aka_vbs_ebml_skip_to(track->src, child.end);
        }
        if (err != ESP_OK) {
            return err;
        }
    }
    if (track->frame < track->frames) {
        track->discard = discard;
    }
    return ESP_OK;
}

// Deals with one element inside a cluster.
static esp_err_t read_cluster_child(mkv_track_t *track, const aka_vbs_element_t *element)
{
    esp_err_t err = ESP_OK;
    if (element->id == ID_TIMESTAMP) {
        err = aka_vbs_ebml_uint(track->src, element, &track->cluster_time);
    } else if (element->id == ID_SIMPLE_BLOCK) {
        err = read_block(track, element);
    } else if (element->id == ID_BLOCK_GROUP) {
        err = read_group(track, element);
    }
    return err == ESP_OK ? aka_vbs_ebml_skip_to(track->src, element->end) : err;
}

// Where the stream may stop at an element boundary without being cut.
static bool may_end_here(const mkv_track_t *track)
{
    return track->head.segment_end == AKA_VBS_EBML_UNKNOWN
           && (!track->in_cluster || track->cluster_end == AKA_VBS_EBML_UNKNOWN);
}

static esp_err_t read_on(mkv_track_t *track)
{
    aka_src_t *src = track->src;
    track->discard = 0;
    while (track->frame >= track->frames && !track->ended) {
        const uint64_t at = src->tell(src);
        if (track->in_cluster && track->cluster_end != AKA_VBS_EBML_UNKNOWN
            && at >= track->cluster_end) {
            track->in_cluster = false;
        }
        if (track->head.segment_end != AKA_VBS_EBML_UNKNOWN && at >= track->head.segment_end) {
            track->ended = true;
            break;
        }
        aka_vbs_element_t element;
        esp_err_t err = aka_vbs_ebml_next(src, &element);
        if (err == ESP_ERR_NOT_FOUND) {
            if (!may_end_here(track)) {
                return ESP_ERR_INVALID_SIZE;
            }
            track->ended = true;
            break;
        }
        if (err != ESP_OK) {
            return err;
        }
        if (track->in_cluster && track->cluster_end == AKA_VBS_EBML_UNKNOWN
            && is_segment_child(element.id)) {
            track->in_cluster = false;
        }
        const uint64_t parent_end =
            track->in_cluster && track->cluster_end != AKA_VBS_EBML_UNKNOWN
                ? track->cluster_end
                : track->head.segment_end;
        const bool unknown = element.end == AKA_VBS_EBML_UNKNOWN;
        if (!unknown && parent_end != AKA_VBS_EBML_UNKNOWN && element.end > parent_end) {
            return ESP_FAIL;
        }
        if (!track->in_cluster && element.id == AKA_VBS_MKV_CLUSTER) {
            track->in_cluster = true;
            track->cluster_end = element.end;
            track->cluster_time = 0;
        } else if (!track->in_cluster
                   && (element.id == AKA_VBS_MKV_EBML || element.id == AKA_VBS_MKV_SEGMENT)) {
            track->ended = true; // another file appended to this one
        } else if (unknown) {
            return ESP_FAIL;
        } else if (track->in_cluster) {
            err = read_cluster_child(track, &element);
        } else {
            err = aka_vbs_ebml_skip_to(src, element.end);
        }
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

// Reads elements until a block of our track is loaded, or the file is over.
static esp_err_t next_block(mkv_track_t *track)
{
    if (track->failed == ESP_OK) {
        track->failed = read_on(track);
    }
    if (track->failed != ESP_OK) {
        track->frames = 0;
        track->frame = 0;
    }
    return track->failed;
}

static esp_err_t mkv_next(aka_vbs_track_t *base, aka_vbs_packet_t *packet)
{
    mkv_track_t *track = (mkv_track_t *)base;
    *packet = (aka_vbs_packet_t){
        .position = AKA_VBS_NO_POSITION, .end_position = AKA_VBS_NO_POSITION};
    const esp_err_t err = next_block(track);
    if (err != ESP_OK) {
        return err;
    }
    if (track->frame >= track->frames) {
        packet->end = true;
        return ESP_OK;
    }
    const size_t size = track->sizes[track->frame];
    packet->data = track->block + track->at;
    packet->len = size;
    if (track->head.strip_len > 0) {
        memcpy(track->joined, track->head.strip, track->head.strip_len);
        memcpy(track->joined + track->head.strip_len, packet->data, size);
        packet->data = track->joined;
        packet->len = size + track->head.strip_len;
    }
    if (track->frame == 0) {
        packet->position = track->block_position - track->first_position;
    }
    track->at += size;
    track->frame++;
    if (track->frame == track->frames) {
        packet->discard = track->discard;
    }
    return ESP_OK;
}

static void rewind_state(mkv_track_t *track)
{
    track->in_cluster = false;
    track->ended = false;
    track->failed = ESP_OK;
    track->frames = 0;
    track->frame = 0;
}

// The timestamp of a cluster, and where the next element of the segment starts.
static esp_err_t look_at_cluster(mkv_track_t *track, const aka_vbs_element_t *cluster,
                                 uint64_t *time, uint64_t *next)
{
    aka_src_t *src = track->src;
    const bool unknown = cluster->end == AKA_VBS_EBML_UNKNOWN;
    *time = 0;
    bool timed = false;
    while (unknown || src->tell(src) < cluster->end) {
        const uint64_t at = src->tell(src);
        aka_vbs_element_t child;
        esp_err_t err = aka_vbs_ebml_next(src, &child);
        if (err != ESP_OK) {
            return err;
        }
        if (unknown && is_segment_child(child.id)) {
            *next = at;
            return ESP_OK;
        }
        if (child.end == AKA_VBS_EBML_UNKNOWN) {
            return ESP_FAIL;
        }
        if (child.id == ID_TIMESTAMP) {
            err = aka_vbs_ebml_uint(src, &child, time);
            timed = true;
        }
        if (timed && !unknown) {
            break; // the size says where the next one is
        }
        if (err == ESP_OK) {
            err = aka_vbs_ebml_skip_to(src, child.end);
        }
        if (err != ESP_OK) {
            return err;
        }
    }
    *next = cluster->end;
    return ESP_OK;
}

// The cluster before the last one that starts at or before `ticks`, or the
// first. Decoding from there to the frame asked for always goes from one cluster
// into the next, where the count shows whether a timestamp was wrong. Damage
// ends the search; decoding from there then runs into it.
static uint64_t find_cluster(mkv_track_t *track, double ticks)
{
    aka_src_t *src = track->src;
    uint64_t best = track->head.first_cluster;
    uint64_t before = best;
    uint64_t at = best;
    while (track->head.segment_end == AKA_VBS_EBML_UNKNOWN || at < track->head.segment_end) {
        aka_vbs_element_t element;
        if (aka_vbs_ebml_skip_to(src, at) != ESP_OK
            || aka_vbs_ebml_next(src, &element) != ESP_OK) {
            break;
        }
        uint64_t next = element.end;
        if (element.id == AKA_VBS_MKV_CLUSTER) {
            uint64_t time = 0;
            if (look_at_cluster(track, &element, &time, &next) != ESP_OK
                || (double)time > ticks) {
                break;
            }
            before = best;
            best = at;
        }
        if (next == AKA_VBS_EBML_UNKNOWN || next <= at) {
            break;
        }
        at = next;
    }
    return before;
}

static esp_err_t mkv_seek(aka_vbs_track_t *base, int64_t aim, int64_t *position)
{
    mkv_track_t *track = (mkv_track_t *)base;
    uint64_t cluster = track->head.first_cluster;
    const bool placeable = track->base.codec->ops->number != NULL
                           || track->head.scale_ns <= SCALE_PLACEABLE_NS;
    if (aim > 0 && placeable) {
        const double rate = track->base.codec->sample_rate;
        const double ns =
            (double)(aim + track->first_position) / rate * NS_PER_S - SEEK_MARGIN_NS;
        cluster = find_cluster(track, ns / (double)track->head.scale_ns);
    }
    rewind_state(track);
    // From the first cluster the position is known without asking a block.
    *position = cluster == track->head.first_cluster ? 0 : AKA_VBS_NO_POSITION;
    return aka_vbs_ebml_skip_to(track->src, cluster);
}

static void mkv_close(aka_vbs_track_t *base)
{
    mkv_track_t *track = (mkv_track_t *)base;
    if (track->base.codec != NULL) {
        track->base.codec->ops->close(track->base.codec);
    }
    heap_caps_free(track->head.setup);
    heap_caps_free(track->block);
    heap_caps_free(track->joined);
    heap_caps_free(track);
}

static const struct aka_vbs_track_ops ops = {
    .next = mkv_next, .seek = mkv_seek, .close = mkv_close};

static size_t block_capacity(size_t packet_bytes)
{
    if (packet_bytes < BLOCK_BYTES_MIN) {
        return BLOCK_BYTES_MIN;
    }
    return packet_bytes < BLOCK_BYTES_MAX ? packet_bytes : BLOCK_BYTES_MAX;
}

// The codec, the buffers, and the first block, which says where time starts.
static esp_err_t prepare(mkv_track_t *track)
{
    aka_vbs_setup_t setup;
    esp_err_t err = aka_vbs_mkv_setup(&track->head, &setup);
    if (err == ESP_OK) {
        err = aka_vbs_codec_open(&setup, &track->base.codec);
    }
    if (err != ESP_OK) {
        return err;
    }
    const aka_vbs_codec_t *codec = track->base.codec;
    track->base.tick = (uint32_t)llround(fmin((double)track->head.scale_ns
                                                  * codec->sample_rate / NS_PER_S,
                                              codec->sample_rate / 20.0));
    track->capacity = block_capacity(codec->packet_bytes);
    track->block = aka_vbs_alloc(track->capacity);
    if (track->head.strip_len > 0) {
        track->joined = aka_vbs_alloc(track->capacity + track->head.strip_len);
    }
    if (track->block == NULL || (track->head.strip_len > 0 && track->joined == NULL)) {
        return ESP_ERR_NO_MEM;
    }
    track->base.total_exact = codec->total_frames > 0;
    track->base.total_frames =
        track->base.total_exact ? codec->total_frames
        : track->head.duration > 0 && track->head.duration < 1e15
            ? (uint64_t)position_of(track, llround(track->head.duration))
            : 0;
    err = next_block(track);
    // A file cut before its first block opens, and reading it says truncated.
    if (err == ESP_ERR_INVALID_SIZE) {
        return ESP_OK;
    }
    if (err == ESP_OK && track->frame < track->frames) {
        track->first_position = track->block_position;
    }
    return err;
}

esp_err_t aka_vbs_mkv_track_open(aka_src_t *src, aka_vbs_track_t **out)
{
    mkv_track_t *track = aka_vbs_zalloc(sizeof(*track));
    if (track == NULL) {
        return ESP_ERR_NO_MEM;
    }
    track->base.ops = &ops;
    track->base.timed = true;
    track->src = src;
    esp_err_t err = aka_vbs_mkv_read_head(src, &track->head);
    if (err == ESP_OK && !src->seekable) {
        // Already inside the first cluster.
        track->in_cluster = true;
        track->cluster_end = track->head.first_cluster_end;
    }
    if (err == ESP_OK) {
        err = prepare(track);
    }
    if (err != ESP_OK) {
        mkv_close(&track->base);
        return err;
    }
    *out = &track->base;
    return ESP_OK;
}
