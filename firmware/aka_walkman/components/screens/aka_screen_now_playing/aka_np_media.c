// The tags and cover of the local file that plays. The player says which file it
// is (aka_np_port.c); a task of this component reads the card, so that neither
// the player nor the UI waits for it. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_np_priv.h"
#include "aka_ui.h"

// Behind the port lock.
static struct {
    uint32_t id; // of the newest request, 0: none yet
    uint16_t cue_track;
    char path[AKA_QUEUE_PATH_MAX]; // "": not a file
} request;

static struct {
    char path[AKA_QUEUE_PATH_MAX]; // whose `media` this is, "": nothing
    aka_np_media_t media;
} result;

static uint32_t served; // the id the serving task has dealt with

void aka_np_media_playing(const char *path, uint16_t cue_track)
{
    aka_np_port_lock();
    request.id = request.id + 1 != 0 ? request.id + 1 : 1;
    request.cue_track = cue_track;
    snprintf(request.path, sizeof(request.path), "%s", path != NULL ? path : "");
    aka_np_port_unlock();
    aka_np_port_wake();
}

bool aka_np_media_get(aka_np_media_t *out)
{
    aka_np_port_lock();
    const bool known = request.path[0] != '\0' && strcmp(request.path, result.path) == 0;
    if (known) {
        *out = result.media;
        if (request.cue_track > 0) {
            out->title[0] = '\0'; // the tags name the whole file, not this part
        }
    }
    aka_np_port_unlock();
    return known;
}

static bool still_wanted(uint32_t id)
{
    aka_np_port_lock();
    const bool wanted = request.id == id;
    aka_np_port_unlock();
    return wanted;
}

static void publish(const char *path, const aka_np_media_t *media)
{
    aka_np_port_lock();
    snprintf(result.path, sizeof(result.path), "%s", path);
    result.media = *media;
    aka_np_port_unlock();
    aka_ui_redraw();
}

// The cover that is already shown for this file, so that it does not blink
// while the file is read again.
static void keep_cover(const char *path, aka_np_media_t *media)
{
    aka_np_port_lock();
    if (strcmp(path, result.path) == 0 && result.media.has_cover) {
        media->has_cover = true;
        memcpy(media->cover, result.media.cover, sizeof(media->cover));
    }
    aka_np_port_unlock();
}

void aka_np_media_serve(void)
{
    // Of the one task that serves: too large for its stack.
    static char path[AKA_QUEUE_PATH_MAX];
    static aka_tags_t tags;
    static aka_tags_cover_t cover;
    static aka_np_media_t media;

    aka_np_port_lock();
    const uint32_t id = request.id;
    snprintf(path, sizeof(path), "%s", request.path);
    aka_np_port_unlock();
    if (id == served) {
        return;
    }
    served = id;
    if (path[0] == '\0') {
        return;
    }

    media = (aka_np_media_t){.kind = aka_np_sniff(path)};
    // A file whose tags cannot be read counts as one without.
    const bool read = aka_tags_read(path, &tags) == ESP_OK;
    if (read) {
        snprintf(media.title, sizeof(media.title), "%s", tags.title);
        snprintf(media.artist, sizeof(media.artist), "%s", tags.artist);
        snprintf(media.album, sizeof(media.album), "%s", tags.album);
    }
    keep_cover(path, &media);
    publish(path, &media); // the text first: the cover takes longer
    if (!read || !still_wanted(id)) {
        return;
    }
    media.has_cover = aka_tags_cover(path, &tags, &cover) == ESP_OK
                      && cover.source != AKA_TAGS_COVER_NONE;
    if (media.has_cover) {
        memcpy(media.cover, cover.bits, sizeof(media.cover));
    }
    publish(path, &media);
}

void aka_np_media_reset(void)
{
    aka_np_port_lock();
    request.id = 0;
    request.cue_track = 0;
    request.path[0] = '\0';
    result.path[0] = '\0';
    result.media = (aka_np_media_t){0};
    served = 0;
    aka_np_port_unlock();
}
