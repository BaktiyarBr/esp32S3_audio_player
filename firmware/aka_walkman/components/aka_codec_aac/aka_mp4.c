// Parsing of the "moov" box. Every size and count comes from the file, so each
// is checked against the bytes that are there. Plain C, tested on the host.
#include <string.h>

#include "aka_mp4.h"

#define BOX_HEADER 8
#define FULL_BOX 4 // version and flags
#define SAMPLE_ENTRY_BYTES 28
#define QT_V1_EXTRA 16
#define QT_V2_EXTRA 36
#define ALAC_COOKIE_BYTES 24
#define MAX_BOX_DEPTH 4

#define ES_TAG 3
#define DECODER_CONFIG_TAG 4
#define DECODER_SPECIFIC_TAG 5
#define OBJECT_MPEG4_AUDIO 0x40
#define OBJECT_MPEG2_AAC_FIRST 0x66
#define OBJECT_MPEG2_AAC_LAST 0x68

typedef struct {
    const uint8_t *data;
    size_t len;
} span_t;

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint64_t be64(const uint8_t *p)
{
    return (uint64_t)be32(p) << 32 | be32(p + 4);
}

// The body of the box at *offset of `parent`, its type, and *offset moved past
// it. False at the end or at a box that does not fit.
static bool next_box(span_t parent, size_t *offset, char type[4], span_t *body)
{
    if (parent.len - *offset < BOX_HEADER) {
        return false;
    }
    const uint8_t *start = parent.data + *offset;
    const size_t left = parent.len - *offset;
    uint64_t size = be32(start);
    size_t header = BOX_HEADER;
    if (size == 1) { // 64-bit size after the type
        if (left < BOX_HEADER + 8) {
            return false;
        }
        size = be64(start + BOX_HEADER);
        header += 8;
    } else if (size == 0) { // the rest
        size = left;
    }
    if (size < header || size > left) {
        return false;
    }
    memcpy(type, start + 4, 4);
    *body = (span_t){start + header, (size_t)size - header};
    *offset += (size_t)size;
    return true;
}

static bool find_box(span_t parent, const char *wanted, span_t *body)
{
    size_t offset = 0;
    char type[4];
    while (next_box(parent, &offset, type, body)) {
        if (memcmp(type, wanted, 4) == 0) {
            return true;
        }
    }
    return false;
}

// A version 0 or 1 box with a creation and a modification time before the
// timescale: mvhd and mdhd.
static uint32_t timescale_of(span_t box)
{
    const size_t at = box.len > 0 && box.data[0] == 1 ? FULL_BOX + 16 : FULL_BOX + 8;
    return box.len >= at + 4 ? be32(box.data + at) : 0;
}

// The first edit that plays media; empty edits (media time -1) are skipped.
static void parse_elst(span_t box, aka_mp4_track_t *track)
{
    if (box.len < FULL_BOX + 4) {
        return;
    }
    const bool wide = box.data[0] == 1;
    const size_t entry = wide ? 20 : 12;
    const uint32_t count = be32(box.data + FULL_BOX);
    const uint8_t *at = box.data + FULL_BOX + 4;
    for (uint32_t i = 0; i < count && (size_t)(box.data + box.len - at) >= entry; i++) {
        const uint64_t duration = wide ? be64(at) : be32(at);
        const int64_t media_time = wide ? (int64_t)be64(at + 8) : (int32_t)be32(at + 4);
        if (media_time >= 0) {
            track->has_edit = true;
            track->edit_media_time = (uint64_t)media_time;
            track->edit_duration = duration;
            return;
        }
        at += entry;
    }
}

// A descriptor of an esds box: a tag, a size of up to four 7-bit bytes, a body.
static bool next_descriptor(span_t parent, size_t *offset, uint8_t *tag, span_t *body)
{
    if (*offset >= parent.len) {
        return false;
    }
    *tag = parent.data[(*offset)++];
    size_t size = 0;
    for (int i = 0; i < 4; i++) {
        if (*offset >= parent.len) {
            return false;
        }
        const uint8_t byte = parent.data[(*offset)++];
        size = size << 7 | (byte & 0x7f);
        if ((byte & 0x80) == 0) {
            break;
        }
    }
    if (size > parent.len - *offset) {
        return false;
    }
    *body = (span_t){parent.data + *offset, size};
    *offset += size;
    return true;
}

static bool find_descriptor(span_t parent, uint8_t wanted, span_t *body)
{
    size_t offset = 0;
    uint8_t tag = 0;
    while (next_descriptor(parent, &offset, &tag, body)) {
        if (tag == wanted) {
            return true;
        }
    }
    return false;
}

static esp_err_t parse_esds(span_t box, aka_mp4_track_t *track)
{
    span_t es;
    if (box.len < FULL_BOX
        || !find_descriptor((span_t){box.data + FULL_BOX, box.len - FULL_BOX}, ES_TAG, &es)
        || es.len < 3) {
        return ESP_FAIL;
    }
    const uint8_t flags = es.data[2];
    size_t at = 3;                 // ES_ID and flags
    at += (flags & 0x80) ? 2 : 0;  // stream dependence
    if ((flags & 0x40) && at < es.len) {
        at += 1 + (size_t)es.data[at]; // URL
    }
    at += (flags & 0x20) ? 2 : 0;  // OCR stream
    span_t config;
    if (at > es.len
        || !find_descriptor((span_t){es.data + at, es.len - at}, DECODER_CONFIG_TAG, &config)
        || config.len < 13) {
        return ESP_FAIL;
    }
    const uint8_t object = config.data[0];
    if (object != OBJECT_MPEG4_AUDIO
        && (object < OBJECT_MPEG2_AAC_FIRST || object > OBJECT_MPEG2_AAC_LAST)) {
        return ESP_ERR_NOT_SUPPORTED; // MP3 and others
    }
    span_t specific;
    if (!find_descriptor((span_t){config.data + 13, config.len - 13}, DECODER_SPECIFIC_TAG,
                         &specific)
        || specific.len < 2) {
        return ESP_FAIL;
    }
    track->codec = AKA_MP4_AAC;
    track->config = specific.data;
    track->config_len = specific.len;
    return ESP_OK;
}

// The esds or alac box of a sample entry, directly or inside QuickTime's "wave".
static esp_err_t parse_codec_boxes(span_t boxes, bool alac, aka_mp4_track_t *track, int depth)
{
    span_t body;
    if (find_box(boxes, alac ? "alac" : "esds", &body)) {
        if (!alac) {
            return parse_esds(body, track);
        }
        if (body.len < FULL_BOX + ALAC_COOKIE_BYTES) {
            return ESP_FAIL;
        }
        track->codec = AKA_MP4_ALAC;
        track->config = body.data + FULL_BOX;
        track->config_len = ALAC_COOKIE_BYTES;
        return ESP_OK;
    }
    if (depth < MAX_BOX_DEPTH && find_box(boxes, "wave", &body)) {
        return parse_codec_boxes(body, alac, track, depth + 1);
    }
    return ESP_FAIL;
}

static esp_err_t parse_stsd(span_t box, aka_mp4_track_t *track)
{
    if (box.len < FULL_BOX + 4) {
        return ESP_FAIL;
    }
    size_t offset = FULL_BOX + 4;
    char type[4];
    span_t entry;
    if (!next_box(box, &offset, type, &entry) || entry.len < SAMPLE_ENTRY_BYTES) {
        return ESP_FAIL;
    }
    const bool alac = memcmp(type, "alac", 4) == 0;
    if (!alac && memcmp(type, "mp4a", 4) != 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const unsigned version = (unsigned)(entry.data[8] << 8 | entry.data[9]);
    const size_t start = SAMPLE_ENTRY_BYTES
                         + (version == 1   ? QT_V1_EXTRA
                            : version == 2 ? QT_V2_EXTRA
                                           : 0);
    if (start > entry.len) {
        return ESP_FAIL;
    }
    return parse_codec_boxes((span_t){entry.data + start, entry.len - start}, alac, track, 0);
}

// The entries of a table box: a count at `at`, then `entry` bytes each.
static bool table_of(span_t box, size_t at, size_t entry, const uint8_t **data, uint32_t *count)
{
    if (box.len < at + 4) {
        return false;
    }
    *count = be32(box.data + at);
    *data = box.data + at + 4;
    return *count <= (box.len - at - 4) / entry;
}

static bool parse_sizes(span_t box, aka_mp4_track_t *track)
{
    if (box.len < FULL_BOX + 8) {
        return false;
    }
    track->sample_size = be32(box.data + FULL_BOX);
    if (track->sample_size != 0) {
        track->sample_count = be32(box.data + FULL_BOX + 4);
        track->stsz = NULL;
        return true;
    }
    return table_of(box, FULL_BOX + 4, 4, &track->stsz, &track->sample_count);
}

// Runs start at chunk 1, move forward and hold at least one sample each.
static bool runs_are_valid(const aka_mp4_track_t *track)
{
    uint32_t previous = 0;
    for (uint32_t i = 0; i < track->stsc_count; i++) {
        const uint32_t first = be32(track->stsc + i * 12);
        if (first <= previous || (i == 0 && first != 1) || be32(track->stsc + i * 12 + 4) == 0) {
            return false;
        }
        previous = first;
    }
    return track->stsc_count > 0;
}

static esp_err_t parse_stbl(span_t stbl, aka_mp4_track_t *track)
{
    span_t stsd, stts, stsc, stsz, stco;
    if (!find_box(stbl, "stsd", &stsd)) {
        return ESP_FAIL;
    }
    esp_err_t err = parse_stsd(stsd, track);
    if (err != ESP_OK) {
        return err;
    }
    track->co64 = !find_box(stbl, "stco", &stco);
    if (track->co64 && !find_box(stbl, "co64", &stco)) {
        return ESP_FAIL;
    }
    if (!find_box(stbl, "stts", &stts) || !find_box(stbl, "stsc", &stsc)) {
        return ESP_FAIL;
    }
    if (!find_box(stbl, "stsz", &stsz)) {
        return ESP_ERR_NOT_SUPPORTED; // the compact "stz2"
    }
    const bool complete = table_of(stts, FULL_BOX, 8, &track->stts, &track->stts_count)
                          && table_of(stsc, FULL_BOX, 12, &track->stsc, &track->stsc_count)
                          && table_of(stco, FULL_BOX, track->co64 ? 8 : 4, &track->chunks,
                                      &track->chunk_count)
                          && parse_sizes(stsz, track);
    if (!complete) {
        return ESP_FAIL;
    }
    // A fragmented file keeps its samples elsewhere and has none here.
    if (track->sample_count == 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return runs_are_valid(track) ? ESP_OK : ESP_FAIL;
}

static esp_err_t parse_trak(span_t trak, aka_mp4_track_t *track)
{
    span_t mdia, hdlr, mdhd, minf, stbl, edts, elst;
    if (!find_box(trak, "mdia", &mdia) || !find_box(mdia, "hdlr", &hdlr) || hdlr.len < 12
        || memcmp(hdlr.data + 8, "soun", 4) != 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!find_box(mdia, "mdhd", &mdhd) || !find_box(mdia, "minf", &minf)
        || !find_box(minf, "stbl", &stbl)) {
        return ESP_FAIL;
    }
    track->media_timescale = timescale_of(mdhd);
    if (track->media_timescale == 0) {
        return ESP_FAIL;
    }
    if (find_box(trak, "edts", &edts) && find_box(edts, "elst", &elst)) {
        parse_elst(elst, track);
    }
    return parse_stbl(stbl, track);
}

esp_err_t aka_aac_mp4_parse(const uint8_t *moov, size_t len, aka_mp4_track_t *track)
{
    const span_t root = {moov, len};
    span_t mvhd = {0};
    const uint32_t movie_timescale = find_box(root, "mvhd", &mvhd) ? timescale_of(mvhd) : 0;
    // Why the last sound track was passed over; damage if there is no track at all.
    esp_err_t result = ESP_FAIL;
    size_t offset = 0;
    char type[4];
    span_t box;
    while (next_box(root, &offset, type, &box)) {
        if (memcmp(type, "trak", 4) != 0) {
            continue;
        }
        aka_mp4_track_t found = {.movie_timescale = movie_timescale};
        const esp_err_t err = parse_trak(box, &found);
        if (err == ESP_OK) {
            *track = found;
            return ESP_OK;
        }
        if (result != ESP_ERR_NOT_SUPPORTED) {
            result = err;
        }
    }
    return result;
}

uint32_t aka_aac_mp4_sample_size(const aka_mp4_track_t *track, uint32_t index)
{
    return track->stsz == NULL ? track->sample_size : be32(track->stsz + (size_t)index * 4);
}

uint64_t aka_aac_mp4_duration(const aka_mp4_track_t *track)
{
    uint64_t total = 0;
    for (uint32_t i = 0; i < track->stts_count; i++) {
        total += (uint64_t)be32(track->stts + (size_t)i * 8)
                 * be32(track->stts + (size_t)i * 8 + 4);
    }
    return total;
}

static uint64_t chunk_offset(const aka_mp4_track_t *track, uint32_t chunk)
{
    return track->co64 ? be64(track->chunks + (size_t)chunk * 8)
                       : be32(track->chunks + (size_t)chunk * 4);
}

static uint32_t samples_per_chunk(const aka_mp4_track_t *track, uint32_t run)
{
    return be32(track->stsc + (size_t)run * 12 + 4);
}

// The stsc run that holds `chunk`, starting the search at `run`.
static uint32_t run_of(const aka_mp4_track_t *track, uint32_t run, uint32_t chunk)
{
    while (run + 1 < track->stsc_count && be32(track->stsc + (size_t)(run + 1) * 12) <= chunk + 1) {
        run++;
    }
    return run;
}

// The size of the samples from `from` up to `to`. A constant size is not summed
// one by one: no table then limits how many samples a file may claim.
static uint64_t bytes_between(const aka_mp4_track_t *track, uint32_t from, uint32_t to)
{
    if (track->stsz == NULL) {
        return (uint64_t)(to - from) * track->sample_size;
    }
    uint64_t bytes = 0;
    for (uint32_t sample = from; sample < to; sample++) {
        bytes += aka_aac_mp4_sample_size(track, sample);
    }
    return bytes;
}

esp_err_t aka_aac_mp4_cursor_seek(const aka_mp4_track_t *track, aka_mp4_cursor_t *cursor,
                                  uint64_t index)
{
    if (index >= track->sample_count) {
        *cursor = (aka_mp4_cursor_t){.sample = track->sample_count};
        return ESP_OK;
    }
    uint64_t first = 0; // sample of the chunk
    uint32_t run = 0;
    for (uint32_t chunk = 0; chunk < track->chunk_count; chunk++) {
        run = run_of(track, run, chunk);
        const uint32_t count = samples_per_chunk(track, run);
        if (index < first + count) {
            aka_mp4_cursor_t at = {
                .sample = (uint32_t)index,
                .chunk = chunk,
                .in_chunk = (uint32_t)(index - first),
                .run = run,
                .offset = chunk_offset(track, chunk),
            };
            at.offset += bytes_between(track, (uint32_t)first, (uint32_t)index);
            *cursor = at;
            return ESP_OK;
        }
        first += count;
    }
    return ESP_FAIL; // the chunks hold fewer samples than there are
}

esp_err_t aka_aac_mp4_cursor_next(const aka_mp4_track_t *track, aka_mp4_cursor_t *cursor,
                                  uint64_t *offset, uint32_t *size)
{
    *size = 0;
    *offset = 0;
    if (cursor->sample >= track->sample_count) {
        return ESP_OK;
    }
    if (cursor->chunk >= track->chunk_count) {
        return ESP_FAIL;
    }
    if (cursor->in_chunk == 0) {
        cursor->offset = chunk_offset(track, cursor->chunk);
    }
    const uint32_t bytes = aka_aac_mp4_sample_size(track, cursor->sample);
    if (bytes == 0) {
        return ESP_FAIL;
    }
    *offset = cursor->offset;
    *size = bytes;
    cursor->offset += bytes;
    cursor->sample++;
    if (++cursor->in_chunk >= samples_per_chunk(track, cursor->run)) {
        cursor->in_chunk = 0;
        cursor->chunk++;
        cursor->run = run_of(track, cursor->run, cursor->chunk);
    }
    return ESP_OK;
}
