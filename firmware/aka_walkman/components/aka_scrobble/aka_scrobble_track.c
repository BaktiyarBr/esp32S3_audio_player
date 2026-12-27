#include <stdio.h>
#include <string.h>

#include "aka_scrobble_track.h"

#define UNKNOWN_ARTIST "Unknown Artist"
#define MS_PER_S 1000

// The file's name as a title, cut between characters.
static void name_title(char *out, size_t size, const char *path, unsigned cue_track)
{
    const char *slash = strrchr(path, '/');
    const char *name = slash != NULL ? slash + 1 : path;
    const char *dot = strrchr(name, '.');
    size_t length = dot != NULL && dot != name ? (size_t)(dot - name) : strlen(name);
    char suffix[16] = "";
    if (cue_track > 0) {
        snprintf(suffix, sizeof(suffix), " #%u", cue_track);
    }
    const size_t room = size - 1 - strlen(suffix);
    if (length > room) {
        length = room;
        while (length > 0 && ((unsigned char)name[length] & 0xc0) == 0x80) {
            length--;
        }
    }
    snprintf(out, size, "%.*s%s", (int)length, name, suffix);
}

void aka_scrobble_describe(aka_scrobble_entry_t *entry, const char *path, unsigned cue_track)
{
    if (path == NULL || path[0] == '\0') {
        return;
    }
    // A CUE track's file is tagged as the whole disc: its title is not the track's.
    if (entry->title[0] == '\0' || cue_track > 0) {
        name_title(entry->title, sizeof(entry->title), path, cue_track);
    }
    if (entry->artist[0] == '\0') {
        snprintf(entry->artist, sizeof(entry->artist), "%s", UNKNOWN_ARTIST);
    }
}

void aka_scrobble_track_new(aka_scrobble_track_t *track, const aka_scrobble_entry_t *meta,
                            uint32_t duration_ms, const aka_scrobble_now_t *now)
{
    const bool playing = track->playing;
    *track = (aka_scrobble_track_t){.playing = playing};
    if (meta == NULL || meta->artist[0] == '\0' || meta->title[0] == '\0') {
        return;
    }
    track->entry = *meta;
    track->entry.duration_s = duration_ms / MS_PER_S;
    track->play = aka_scrobble_play_start(duration_ms, now->now_ms);
}

// The start is when it was first heard, not when it was loaded: a track that
// comes up paused may wait for hours.
static void note_start(aka_scrobble_track_t *track, const aka_scrobble_now_t *now)
{
    if (track->heard || !track->play.active) {
        return;
    }
    track->heard = true;
    track->entry.up_s = (uint32_t)(now->now_ms / MS_PER_S);
    track->entry.start = now->unix_now;
}

bool aka_scrobble_track_step(aka_scrobble_track_t *track, bool playing,
                             const aka_scrobble_now_t *now, aka_scrobble_entry_t *out)
{
    track->playing = playing;
    if (playing) {
        note_start(track, now);
    }
    if (!aka_scrobble_play_step(&track->play, playing, now->now_ms, now->fast)) {
        return false;
    }
    *out = track->entry;
    out->played_s = track->play.played_ms / MS_PER_S;
    // The clock may have been set while it played.
    if (out->start == 0 && now->unix_now > 0) {
        out->start = now->unix_now - (int64_t)(now->now_ms / MS_PER_S - out->up_s);
    }
    return true;
}
