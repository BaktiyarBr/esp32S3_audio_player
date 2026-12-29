// The aka_codec decoder for Vorbis and Opus in Ogg, and for FLAC, Vorbis and
// Opus in Matroska. Frames come out as they are encoded: what the Opus encoder
// put in front is reported as the delay, for the player to trim. A seek lands
// on the frame asked for, by decoding up to it, so that what it says has been
// seen. read() and seek() need about 16 KB of stack. Plain C, tested on the
// host.
#include <string.h>

#include "aka_codec.h"
#include "aka_vbs_priv.h"
#include "aka_vbs_replay.h"
#include "aka_vbs_track.h"
#include "esp_log.h"

#define OGG_MAGIC "OggS"
#define EBML_MAGIC "\x1a\x45\xdf\xa3"
#define FRAMES_LIMIT (INT64_MAX / 4) // keeps sums of positions from overflowing
// Packets that tell how a container's timestamps relate to the positions.
#define CLOCK_PACKETS 64
// How far a timestamp may be from a packet's number: a tenth of a second.
#define SLACK_PER_SECOND 10
// How far one may be from the counted position, where there is no number: half
// of the shortest packet seen, so that a lost one shows and a muxer's uneven
// times do not; but what rounding alone does at the least, which is one and a
// half steps of the timestamps and no less than 2 ms.
#define JITTER_PER_SECOND 500

typedef struct {
    aka_vbs_replay_t replay;
    aka_src_t *src; // as the track reads it
    bool seekable;
    aka_vbs_track_t *track;
    int64_t position; // of the next frame to come out
    bool placed;      // false after a seek until a packet says where it is
    uint32_t usable;  // frames of the current packet still to hand out
    bool numbered;        // the numbers below are known
    int64_t number_first; // of the file's first packet
    int64_t number_base;  // what the packets' numbers count position 0 as
    bool lost;            // a seek found numbers that do not count from the start
    bool counted;        // position was counted from the start, not asked for
    int64_t clock_sum;   // of timestamp minus counted position
    uint32_t clock_count;
    int64_t discarded; // frames dropped as padding since the last timestamp
    uint32_t shortest; // frames of the shortest packet so far; 0 before the first
    bool ended;
    esp_err_t failed; // why nothing more can be decoded
} decoder_t;

// A file cut inside its magic is recognised too, and then called truncated.
static bool starts_as(const uint8_t *head, size_t len, const char *magic)
{
    return len > 0
           && memcmp(head, magic, len < AKA_VBS_MAGIC_BYTES ? len : AKA_VBS_MAGIC_BYTES) == 0;
}

static bool vorbis_probe(const uint8_t *head, size_t len)
{
    return starts_as(head, len, OGG_MAGIC) || starts_as(head, len, EBML_MAGIC);
}

// The position a packet's own number gives it. Frames that are missing in front
// of it are damage; numbers that start again belong to an appended stream, which
// only counting from the start can place: its timestamps disagree.
static esp_err_t place_numbered(decoder_t *decoder, const aka_vbs_packet_t *packet, int64_t number)
{
    if (!decoder->numbered) {
        decoder->number_first = number;
        decoder->number_base = number;
        decoder->numbered = true;
    }
    const int64_t at = number - decoder->number_base;
    if (!decoder->counted && packet->position != AKA_VBS_NO_POSITION) {
        const int64_t slack = decoder->track->codec->sample_rate / SLACK_PER_SECOND;
        const int64_t apart = packet->position - at;
        decoder->lost |= apart > slack || apart < -slack;
    }
    if (!decoder->placed) {
        decoder->position = at;
        decoder->placed = true;
    } else if (at > decoder->position) {
        return ESP_FAIL;
    } else if (at < decoder->position) {
        decoder->number_base = number - decoder->position;
        decoder->track->total_exact = false; // it was the first part's
    }
    return ESP_OK;
}

// Timestamps need not count from the same point as positions do; what is between
// the two is what the first packets showed.
static int64_t clock_offset(const decoder_t *decoder)
{
    const int64_t count = decoder->clock_count;
    return count > 0 ? (decoder->clock_sum + count / 2) / count : 0;
}

// A timestamp as a position. Timestamps are rounded, which the grid undoes.
static int64_t from_clock(const decoder_t *decoder, int64_t timestamp)
{
    const int64_t grid = decoder->track->codec->grid;
    const int64_t position = timestamp - clock_offset(decoder);
    if (grid == 0 || position <= 0) {
        return position;
    }
    return (position + grid / 2) / grid * grid;
}

static void learn_clock(decoder_t *decoder, int64_t timestamp)
{
    if (decoder->counted && decoder->clock_count < CLOCK_PACKETS) {
        decoder->clock_sum += timestamp - decoder->position;
        decoder->clock_count++;
    }
}

static int64_t clock_rounding(const decoder_t *decoder)
{
    const int64_t least = decoder->track->codec->sample_rate / JITTER_PER_SECOND;
    const int64_t ticks = (int64_t)decoder->track->tick * 3 / 2;
    return ticks > least ? ticks : least;
}

static int64_t clock_slack(const decoder_t *decoder)
{
    const int64_t half = decoder->shortest / 2;
    const int64_t least = clock_rounding(decoder);
    return half > least ? half : least;
}

// How far a timestamp is from saying that its packet starts at `position`.
static int64_t apart(const decoder_t *decoder, int64_t timestamp, int64_t position)
{
    const int64_t difference = timestamp - clock_offset(decoder) - position;
    return difference < 0 ? -difference : difference;
}

// Packets without a number: the first after a seek is placed by its timestamp,
// and every later timestamp has to agree with the count. One that does not
// means that packets were lost, or that the file says the wrong time. Muxers
// differ on whether timestamps count the frames they had dropped as padding.
static esp_err_t place_timed(decoder_t *decoder, const aka_vbs_packet_t *packet)
{
    if (!decoder->placed) {
        decoder->position = from_clock(decoder, packet->position);
        decoder->placed = true;
        return ESP_OK;
    }
    if (decoder->clock_count > 0) {
        const int64_t slack = clock_slack(decoder);
        // Padding is judged by the next timestamp, once: nothing is left over
        // that a lost packet could later pass as.
        const int64_t dropped = decoder->discarded;
        decoder->discarded = 0;
        const int64_t without = apart(decoder, packet->position, decoder->position);
        const int64_t with = apart(decoder, packet->position, decoder->position + dropped);
        // Only an exact fit: a packet lost behind a trimmed one is nearly one.
        if (with < without && with <= clock_rounding(decoder)) {
            // Counted: positions follow the timestamps, as they do after a seek.
            decoder->position += dropped;
            return ESP_OK;
        }
        if (without > slack) {
            return ESP_FAIL;
        }
    }
    learn_clock(decoder, packet->position);
    return ESP_OK;
}

// How many of the packet's `frames` count, and where they belong.
static esp_err_t place(decoder_t *decoder, const aka_vbs_packet_t *packet, uint32_t frames)
{
    if (frames > 0 && (decoder->shortest == 0 || frames < decoder->shortest)) {
        decoder->shortest = frames;
    }
    if (decoder->track->codec->ops->number == NULL && frames > 0
        && packet->position != AKA_VBS_NO_POSITION) {
        const esp_err_t err = place_timed(decoder, packet);
        if (err != ESP_OK) {
            return err;
        }
    }
    if (decoder->placed && packet->end_position != AKA_VBS_NO_POSITION) {
        const int64_t end = packet->end_position;
        if (packet->last && decoder->position + frames > end) {
            frames = end > decoder->position ? (uint32_t)(end - decoder->position) : 0;
        } else if (!packet->last) {
            decoder->position = end - frames; // the file knows better
        }
    }
    const uint32_t dropped = packet->discard < frames ? packet->discard : frames;
    decoder->discarded += dropped;
    decoder->usable = frames - dropped;
    return ESP_OK;
}

// Decodes the next packet.
static esp_err_t step(decoder_t *decoder)
{
    aka_vbs_packet_t packet;
    esp_err_t err = decoder->track->ops->next(decoder->track, &packet);
    if (err != ESP_OK) {
        return err;
    }
    if (packet.end) {
        decoder->ended = true;
        return ESP_OK;
    }
    aka_vbs_codec_t *codec = decoder->track->codec;
    if (codec->ops->number != NULL) {
        const int64_t number = codec->ops->number(codec, packet.data, packet.len);
        err = number < 0 ? ESP_FAIL : place_numbered(decoder, &packet, number);
    }
    if (err == ESP_OK) {
        err = codec->ops->decode(codec, packet.data, packet.len);
    }
    if (err == ESP_OK) {
        err = place(decoder, &packet, codec->ops->available(codec));
    }
    return err;
}

static void hand_out(decoder_t *decoder, int32_t *stereo, uint32_t count)
{
    aka_vbs_codec_t *codec = decoder->track->codec;
    codec->ops->take(codec, stereo, count);
    decoder->position += count;
    decoder->usable -= count;
}

static esp_err_t vorbis_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    decoder_t *decoder = state;
    size_t done = 0;
    while (done < max_frames) {
        if (decoder->usable > 0) {
            // Position 0 may lie inside a stream; what is before it is dropped.
            const bool before = decoder->position < 0;
            const uint64_t wanted = before ? (uint64_t)-decoder->position : max_frames - done;
            const uint32_t count = wanted < decoder->usable ? (uint32_t)wanted : decoder->usable;
            hand_out(decoder, before ? NULL : frames + done * AKA_VBS_OUT_CHANNELS, count);
            done += before ? 0 : count;
            continue;
        }
        if (decoder->failed != ESP_OK || decoder->ended) {
            break;
        }
        decoder->failed = step(decoder);
    }
    *got = done;
    return decoder->failed;
}

// Puts the track back to decode from at or before `aim`, with nothing left over.
static esp_err_t restart(decoder_t *decoder, int64_t aim)
{
    int64_t position = AKA_VBS_NO_POSITION;
    const esp_err_t err = decoder->track->ops->seek(decoder->track, aim, &position);
    if (err != ESP_OK) {
        return err;
    }
    decoder->track->codec->ops->reset(decoder->track->codec);
    decoder->usable = 0;
    decoder->ended = false;
    decoder->failed = ESP_OK;
    decoder->placed = position != AKA_VBS_NO_POSITION;
    decoder->position = decoder->placed ? position : 0;
    decoder->counted = position == decoder->track->start;
    decoder->lost = false;
    decoder->discarded = 0;
    decoder->number_base = decoder->number_first;
    return ESP_OK;
}

// Decodes and drops up to `target`. *behind: it started too late or in a place
// it cannot tell, so that the seek has to be made again from the start.
static esp_err_t run_to(decoder_t *decoder, int64_t target, bool *behind)
{
    *behind = false;
    for (;;) {
        if (decoder->lost || (decoder->placed && decoder->position > target)) {
            *behind = true;
            return ESP_OK;
        }
        if (decoder->usable > 0) {
            const int64_t ahead = target - decoder->position;
            if (decoder->placed && ahead < decoder->usable) {
                hand_out(decoder, NULL, (uint32_t)ahead);
                return ESP_OK;
            }
            hand_out(decoder, NULL, decoder->usable);
            continue;
        }
        if (decoder->ended) {
            *behind = !decoder->placed;
            return ESP_OK;
        }
        const esp_err_t err = step(decoder);
        if (err != ESP_OK) {
            return err;
        }
    }
}

// Whether enough of the first packets have been seen to make sense of the
// numbers or timestamps of one found by a seek.
static bool knows_start(const decoder_t *decoder)
{
    if (decoder->track->codec->ops->number != NULL) {
        return decoder->numbered;
    }
    return !decoder->track->timed || decoder->clock_count >= CLOCK_PACKETS;
}

static esp_err_t learn_start(decoder_t *decoder)
{
    if (knows_start(decoder)) {
        return ESP_OK;
    }
    esp_err_t err = restart(decoder, 0);
    decoder->clock_sum = 0;
    decoder->clock_count = 0;
    while (err == ESP_OK && !knows_start(decoder) && !decoder->ended) {
        err = step(decoder);
        hand_out(decoder, NULL, decoder->usable);
    }
    return err;
}

static esp_err_t seek_frame(decoder_t *decoder, int64_t target)
{
    bool behind = false;
    const int64_t aim = target - decoder->track->codec->preroll;
    esp_err_t err = learn_start(decoder);
    if (err == ESP_OK) {
        err = restart(decoder, aim);
    }
    if (err == ESP_OK) {
        err = run_to(decoder, target, &behind);
    }
    if (err == ESP_OK && behind && aim > 0) {
        err = restart(decoder, 0);
        if (err == ESP_OK) {
            err = run_to(decoder, target, &behind);
        }
    }
    // The file declares frames it does not have. (A target behind what it
    // declares is not cut to that here: appended files have more.)
    if (err == ESP_OK && decoder->track->total_exact && decoder->position < target
        && decoder->position < (int64_t)decoder->track->total_frames) {
        err = ESP_ERR_INVALID_SIZE;
    }
    return err;
}

static esp_err_t vorbis_seek(void *state, uint64_t frame, uint64_t *got)
{
    decoder_t *decoder = state;
    if (!decoder->seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const int64_t target = frame < FRAMES_LIMIT ? (int64_t)frame : FRAMES_LIMIT;
    const esp_err_t err = seek_frame(decoder, target);
    if (err != ESP_OK) {
        // Where the decoder stopped is no place to carry on from.
        decoder->failed = err;
        decoder->usable = 0;
        return err;
    }
    *got = decoder->position > 0 ? (uint64_t)decoder->position : 0;
    return ESP_OK;
}

static esp_err_t vorbis_info_get(void *state, aka_codec_info_t *info)
{
    const decoder_t *decoder = state;
    const aka_vbs_codec_t *codec = decoder->track->codec;
    *info = (aka_codec_info_t){
        .sample_rate = codec->sample_rate,
        .bit_depth = codec->bit_depth,
        .channels = AKA_VBS_OUT_CHANNELS,
        .total_frames = decoder->track->total_frames,
        .encoder_delay = codec->delay,
    };
    return ESP_OK;
}

static void vorbis_close_state(void *state)
{
    decoder_t *decoder = state;
    if (decoder->track != NULL) {
        decoder->track->ops->close(decoder->track);
    }
    heap_caps_free(decoder);
}

static esp_err_t open_track(decoder_t *decoder, aka_src_t *src)
{
    size_t got = 0;
    const esp_err_t err = aka_vbs_replay_peek(&decoder->replay, src, &got, &decoder->src);
    if (err != ESP_OK) {
        return err;
    }
    if (got < AKA_VBS_MAGIC_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (starts_as(decoder->replay.head, got, OGG_MAGIC)) {
        return aka_vbs_ogg_track_open(decoder->src, &decoder->track);
    }
    if (starts_as(decoder->replay.head, got, EBML_MAGIC)) {
        return aka_vbs_mkv_track_open(decoder->src, &decoder->track);
    }
    return ESP_ERR_NOT_SUPPORTED;
}

static esp_err_t vorbis_open(aka_src_t *src, void **state)
{
    decoder_t *decoder = aka_vbs_zalloc(sizeof(*decoder));
    if (decoder == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = open_track(decoder, src);
    if (err != ESP_OK) {
        vorbis_close_state(decoder);
        return err;
    }
    decoder->seekable = src->seekable;
    decoder->placed = true;
    decoder->position = decoder->track->start;
    decoder->counted = true;
    *state = decoder;
    return ESP_OK;
}

static const struct aka_decoder_ops vorbis_ops = {.open = vorbis_open,
                                                  .info = vorbis_info_get,
                                                  .read = vorbis_read,
                                                  .seek = vorbis_seek,
                                                  .close = vorbis_close_state};

AKA_DECODER(vorbis, "ogg opus mka", "audio/ogg audio/opus", vorbis_probe, &vorbis_ops);
