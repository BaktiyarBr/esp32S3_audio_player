#include <stdlib.h>
#include <string.h>

#include "aka_sp_mem.h"
#include "aka_sp_pb.h"
#include "aka_sp_spirc.h"
#include "aka_sp_text.h"

#define PROTOCOL_VERSION "2.7.1"
#define SOFTWARE_VERSION "1.0.0"
#define URI_MAX 128
#define ID_CHARS 22
#define VOLUME_STEPS 64
#define DEVICE_SPEAKER 4
#define TRACK_FIELD 27 // of the State message

// ---------------- reading ----------------

static void read_state(aka_sp_frame_t *frame)
{
    aka_sp_pb_reader_t reader;
    aka_sp_pb_field_t field;
    aka_sp_pb_open(&reader, frame->state, frame->state_len);
    while (aka_sp_pb_next(&reader, &field)) {
        switch (field.number) {
        case 2: aka_sp_pb_text(&field, frame->context, sizeof(frame->context)); break;
        case 4: frame->position_ms = (uint32_t)field.value; break;
        case 5: frame->status = (uint32_t)field.value; break;
        case 26: frame->index = (uint32_t)field.value; break;
        default: break;
        }
    }
}

static void read_sender(aka_sp_frame_t *frame, const aka_sp_pb_field_t *device)
{
    frame->sender_active = aka_sp_pb_find_uint(device->data, device->len, 10, 0) != 0;
    frame->sender_active_since =
        (int64_t)aka_sp_pb_find_uint(device->data, device->len, 15, 0);
}

bool aka_sp_spirc_read(const uint8_t *data, size_t len, const char *own_ident,
                       aka_sp_frame_t *frame)
{
    memset(frame, 0, sizeof(*frame));
    aka_sp_pb_reader_t reader;
    aka_sp_pb_field_t field;
    bool named = false;   // the frame lists recipients
    bool listed = false; // and we are one
    aka_sp_pb_open(&reader, data, len);
    while (aka_sp_pb_next(&reader, &field)) {
        switch (field.number) {
        case 2: aka_sp_pb_text(&field, frame->ident, sizeof(frame->ident)); break;
        case 5: frame->type = (uint32_t)field.value; break;
        case 7: read_sender(frame, &field); break;
        case 12:
            frame->state = field.data;
            frame->state_len = field.len;
            break;
        case 13: frame->seek_ms = (uint32_t)field.value; break;
        case 14: frame->volume = (uint32_t)field.value; break;
        case 18:
            named = true;
            listed |= field.data != NULL && field.len == strlen(own_ident)
                      && memcmp(field.data, own_ident, field.len) == 0;
            break;
        default: break;
        }
    }
    if (reader.bad) {
        return false;
    }
    if (frame->state != NULL) {
        read_state(frame);
    }
    frame->volume =
        frame->volume > AKA_SP_VOLUME_FULL ? AKA_SP_VOLUME_FULL : frame->volume;
    frame->for_us = strcmp(frame->ident, own_ident) != 0 && (!named || listed);
    return true;
}

// ---------------- the track list ----------------

void aka_sp_tracks_free(aka_sp_tracks_t *tracks)
{
    free(tracks->data);
    free(tracks->starts);
    *tracks = (aka_sp_tracks_t){0};
}

bool aka_sp_tracks_take(aka_sp_tracks_t *tracks, const uint8_t *state, size_t len)
{
    aka_sp_tracks_free(tracks);
    // Once to measure, once to copy.
    size_t count = 0;
    size_t bytes = 0;
    bool cut = false;
    aka_sp_pb_reader_t reader;
    aka_sp_pb_field_t field;
    aka_sp_pb_open(&reader, state, len);
    while (aka_sp_pb_next(&reader, &field)) {
        if (field.number != TRACK_FIELD || field.type != AKA_SP_PB_BYTES) {
            continue;
        }
        if (cut || count >= AKA_SP_TRACKS_MAX || field.len > AKA_SP_TRACK_BYTES_MAX - bytes) {
            cut = true;
            continue;
        }
        count++;
        bytes += field.len;
    }
    if (reader.bad) {
        return false;
    }
    tracks->data = aka_sp_malloc(bytes > 0 ? bytes : 1);
    tracks->starts = aka_sp_malloc((count + 1) * sizeof(tracks->starts[0]));
    if (tracks->data == NULL || tracks->starts == NULL) {
        aka_sp_tracks_free(tracks);
        return false;
    }
    size_t at = 0;
    aka_sp_pb_open(&reader, state, len);
    while (tracks->count < count && aka_sp_pb_next(&reader, &field)) {
        if (field.number != TRACK_FIELD || field.type != AKA_SP_PB_BYTES) {
            continue;
        }
        tracks->starts[tracks->count++] = (uint32_t)at;
        if (field.len > 0) {
            memcpy(tracks->data + at, field.data, field.len);
            at += field.len;
        }
    }
    tracks->starts[tracks->count] = (uint32_t)at;
    tracks->cut = cut;
    return true;
}

bool aka_sp_tracks_get(const aka_sp_tracks_t *tracks, size_t index, uint8_t gid[16],
                       bool *episode)
{
    if (index >= tracks->count) {
        return false;
    }
    const uint8_t *entry = tracks->data + tracks->starts[index];
    const size_t len = tracks->starts[index + 1] - tracks->starts[index];
    char uri[URI_MAX] = "";
    aka_sp_pb_field_t field;
    if (aka_sp_pb_find(entry, len, 2, &field)) {
        aka_sp_pb_text(&field, uri, sizeof(uri));
    }
    *episode = strncmp(uri, "spotify:episode:", 16) == 0;
    if (aka_sp_pb_find(entry, len, 1, &field) && field.len == 16) {
        memcpy(gid, field.data, 16);
        return true;
    }
    // Only an address: its last part is the id.
    const bool known = *episode || strncmp(uri, "spotify:track:", 14) == 0;
    const char *last = strrchr(uri, ':');
    return known && last != NULL && strlen(last + 1) == ID_CHARS
           && aka_sp_base62_id(last + 1, ID_CHARS, gid);
}

// ---------------- writing ----------------

static void capability(aka_sp_pb_writer_t *w, uint32_t type, int value,
                       const char *const *texts, size_t count)
{
    const size_t mark = aka_sp_pb_open_message(w, 17);
    aka_sp_pb_put_uint(w, 1, type);
    if (value >= 0) {
        aka_sp_pb_put_uint(w, 2, (uint64_t)value);
    }
    for (size_t i = 0; i < count; i++) {
        aka_sp_pb_put_string(w, 3, texts[i]);
    }
    aka_sp_pb_close_message(w, mark);
}

static void capabilities(aka_sp_pb_writer_t *w)
{
    static const char *const CONTEXTS[] = {"album",   "playlist", "search",
                                           "inbox",   "toplist",  "starred",
                                           "publishedstarred",    "track"};
    static const char *const TYPES[] = {"audio/track", "audio/episode",
                                        "audio/episode+track"};
    capability(w, 2, 1, NULL, 0);              // can be the player
    capability(w, 4, DEVICE_SPEAKER, NULL, 0); // kind of device
    capability(w, 5, 1, NULL, 0);              // gaia EQ connect id
    capability(w, 6, 0, NULL, 0);              // no logout from the app
    capability(w, 13, 1, NULL, 0);             // playlists of version 2
    capability(w, 7, 1, NULL, 0);              // observable
    capability(w, 8, VOLUME_STEPS, NULL, 0);
    capability(w, 1, -1, CONTEXTS, sizeof(CONTEXTS) / sizeof(CONTEXTS[0]));
    capability(w, 9, -1, TYPES, sizeof(TYPES) / sizeof(TYPES[0]));
}

static void device_state(aka_sp_pb_writer_t *w, const aka_sp_own_t *own)
{
    const size_t mark = aka_sp_pb_open_message(w, 7);
    aka_sp_pb_put_string(w, 1, SOFTWARE_VERSION);
    aka_sp_pb_put_uint(w, 10, own->active ? 1 : 0);
    aka_sp_pb_put_uint(w, 11, 1); // can play
    aka_sp_pb_put_uint(w, 12, own->volume);
    aka_sp_pb_put_string(w, 13, own->name);
    if (own->active_since != 0) {
        aka_sp_pb_put_uint(w, 15, (uint64_t)own->active_since);
    }
    capabilities(w);
    aka_sp_pb_close_message(w, mark);
}

static void state(aka_sp_pb_writer_t *w, const aka_sp_own_t *own)
{
    const size_t mark = aka_sp_pb_open_message(w, 12);
    if (own->context != NULL && own->context[0] != '\0') {
        aka_sp_pb_put_string(w, 2, own->context);
    }
    aka_sp_pb_put_uint(w, 4, own->position_ms);
    aka_sp_pb_put_uint(w, 5, own->status);
    aka_sp_pb_put_uint(w, 7, (uint64_t)own->measured_at);
    aka_sp_pb_put_uint(w, 13, 0); // shuffle and repeat are not offered
    aka_sp_pb_put_uint(w, 14, 0);
    aka_sp_pb_put_uint(w, 26, own->index);
    const aka_sp_tracks_t *tracks = own->tracks;
    for (size_t i = 0; tracks != NULL && i < tracks->count; i++) {
        aka_sp_pb_put_bytes(w, TRACK_FIELD, tracks->data + tracks->starts[i],
                            tracks->starts[i + 1] - tracks->starts[i]);
    }
    aka_sp_pb_close_message(w, mark);
}

size_t aka_sp_spirc_write(const aka_sp_own_t *own, uint8_t *out, size_t size)
{
    aka_sp_pb_writer_t w;
    aka_sp_pb_start(&w, out, size);
    aka_sp_pb_put_uint(&w, 1, 1); // version
    aka_sp_pb_put_string(&w, 2, own->ident);
    aka_sp_pb_put_string(&w, 3, PROTOCOL_VERSION);
    aka_sp_pb_put_uint(&w, 4, own->number);
    aka_sp_pb_put_uint(&w, 5, own->type);
    device_state(&w, own);
    state(&w, own);
    aka_sp_pb_put_uint(&w, 17, (uint64_t)own->now_ms); // state update id
    if (own->recipient != NULL && own->recipient[0] != '\0') {
        aka_sp_pb_put_string(&w, 18, own->recipient);
    }
    return w.overflow ? 0 : w.len;
}
