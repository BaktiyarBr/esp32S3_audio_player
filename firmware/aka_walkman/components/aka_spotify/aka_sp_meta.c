#include <string.h>

#include "aka_sp_meta.h"
#include "aka_sp_pb.h"

#define TRACK_RESTRICTION 11
#define EPISODE_RESTRICTION 75
#define AUDIO_FILE 12
#define ALTERNATIVE 13
#define IMAGE_SMALL 1
#define FORMATS 3 // Ogg Vorbis 96, 160, 320, numbered 0 to 2

static bool listed(const aka_sp_pb_field_t *codes, const char *country)
{
    for (size_t i = 0; i + 1 < codes->len; i += 2) {
        if (codes->data[i] == (uint8_t)country[0] && codes->data[i + 1] == (uint8_t)country[1]) {
            return true;
        }
    }
    return false;
}

// Whether the restrictions of `message` (field `number`) keep it from `country`.
// The first one that names countries decides.
static bool restricted(const uint8_t *message, size_t len, uint32_t number, const char *country)
{
    if (strlen(country) != 2) {
        return false;
    }
    aka_sp_pb_reader_t reader;
    aka_sp_pb_field_t field;
    aka_sp_pb_open(&reader, message, len);
    while (aka_sp_pb_next(&reader, &field)) {
        if (field.number != number || field.data == NULL) {
            continue;
        }
        aka_sp_pb_field_t codes;
        if (aka_sp_pb_find(field.data, field.len, 2, &codes)) {
            return !listed(&codes, country);
        }
        if (aka_sp_pb_find(field.data, field.len, 3, &codes)) {
            return listed(&codes, country);
        }
    }
    return false;
}

// The best Ogg Vorbis file among those of `message`.
static bool pick_file(const uint8_t *message, size_t len, aka_sp_meta_t *out)
{
    static const uint16_t KBPS[FORMATS] = {96, 160, 320};
    int best = -1;
    aka_sp_pb_reader_t reader;
    aka_sp_pb_field_t field;
    aka_sp_pb_open(&reader, message, len);
    while (aka_sp_pb_next(&reader, &field)) {
        if (field.number != AUDIO_FILE || field.data == NULL) {
            continue;
        }
        aka_sp_pb_field_t id;
        const uint64_t format = aka_sp_pb_find_uint(field.data, field.len, 2, 0);
        if (format < FORMATS && (int)format > best && aka_sp_pb_find(field.data, field.len, 1, &id)
            && id.len == sizeof(out->file)) {
            best = (int)format;
            memcpy(out->file, id.data, sizeof(out->file));
        }
    }
    if (best < 0) {
        return false;
    }
    out->kbps = KBPS[best];
    return true;
}

static bool take_gid(const uint8_t *message, size_t len, aka_sp_meta_t *out)
{
    aka_sp_pb_field_t gid;
    if (!aka_sp_pb_find(message, len, 1, &gid) || gid.len != sizeof(out->gid)) {
        return false;
    }
    memcpy(out->gid, gid.data, sizeof(out->gid));
    return true;
}

// The track itself, or the first alternative that may be played here.
static bool pick_track(const uint8_t *data, size_t len, const char *country, aka_sp_meta_t *out)
{
    if (!restricted(data, len, TRACK_RESTRICTION, country) && pick_file(data, len, out)
        && take_gid(data, len, out)) {
        return true;
    }
    aka_sp_pb_reader_t reader;
    aka_sp_pb_field_t field;
    aka_sp_pb_open(&reader, data, len);
    while (aka_sp_pb_next(&reader, &field)) {
        if (field.number == ALTERNATIVE && field.data != NULL
            && !restricted(field.data, field.len, TRACK_RESTRICTION, country)
            && pick_file(field.data, field.len, out) && take_gid(field.data, field.len, out)) {
            return true;
        }
    }
    return false;
}

// The small picture of an image group, else the first one.
static void take_cover(const aka_sp_pb_field_t *group, aka_sp_meta_t *out)
{
    aka_sp_pb_reader_t reader;
    aka_sp_pb_field_t image;
    aka_sp_pb_open(&reader, group->data, group->len);
    while (aka_sp_pb_next(&reader, &image)) {
        aka_sp_pb_field_t id;
        if (image.number != 1 || image.data == NULL
            || !aka_sp_pb_find(image.data, image.len, 1, &id) || id.len != sizeof(out->cover)) {
            continue;
        }
        const bool small = aka_sp_pb_find_uint(image.data, image.len, 2, 0) == IMAGE_SMALL;
        if (small || !out->has_cover) {
            memcpy(out->cover, id.data, sizeof(out->cover));
            out->has_cover = true;
        }
        if (small) {
            return;
        }
    }
}

static void names(const uint8_t *data, size_t len, bool episode, aka_sp_meta_t *out)
{
    aka_sp_pb_field_t field;
    if (aka_sp_pb_find(data, len, 2, &field)) {
        aka_sp_pb_text(&field, out->title, sizeof(out->title));
    }
    out->duration_ms = 0;
    const int32_t duration = aka_sp_pb_sint32(aka_sp_pb_find_uint(data, len, 7, 0));
    out->duration_ms = duration > 0 ? (uint32_t)duration : 0;
    if (episode) {
        if (aka_sp_pb_find(data, len, 68, &field)) {
            take_cover(&field, out);
        }
        return;
    }
    aka_sp_pb_field_t name;
    if (aka_sp_pb_find(data, len, 4, &field) // the first artist
        && aka_sp_pb_find(field.data, field.len, 2, &name)) {
        aka_sp_pb_text(&name, out->artist, sizeof(out->artist));
    }
    if (aka_sp_pb_find(data, len, 3, &field)) {
        if (aka_sp_pb_find(field.data, field.len, 2, &name)) {
            aka_sp_pb_text(&name, out->album, sizeof(out->album));
        }
        aka_sp_pb_field_t group;
        if (aka_sp_pb_find(field.data, field.len, 17, &group)) {
            take_cover(&group, out);
        }
    }
}

aka_sp_meta_result_t aka_sp_meta_read(const uint8_t *data, size_t len, bool episode,
                                      const char *country, aka_sp_meta_t *out)
{
    memset(out, 0, sizeof(*out));
    // The whole message is walked once, so that damage is told from absence.
    aka_sp_pb_reader_t reader;
    aka_sp_pb_field_t field;
    aka_sp_pb_open(&reader, data, len);
    while (aka_sp_pb_next(&reader, &field)) {
    }
    if (reader.bad || len == 0) {
        return AKA_SP_META_DAMAGED;
    }
    names(data, len, episode, out);
    const bool found = episode ? !restricted(data, len, EPISODE_RESTRICTION, country)
                                     && pick_file(data, len, out) && take_gid(data, len, out)
                               : pick_track(data, len, country, out);
    return found ? AKA_SP_META_OK : AKA_SP_META_UNAVAILABLE;
}
