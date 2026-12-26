// The ReplayGain tags of a track, read in a task of their own: reading the card
// allocates and takes a while, and neither belongs in the path of the audio.
// The transform asks, and waits a moment so that a track starts at its own
// gain. Plain C, tested on the host.
#include <string.h>

#include "aka_dsp_port.h"
#include "aka_dsp_priv.h"
#include "aka_queue.h"

#define US_PER_MS 1000

// Behind the shared lock.
static struct {
    uint32_t id; // of the newest request, 0: none yet
    char path[AKA_QUEUE_PATH_MAX];
} request;

static struct {
    uint32_t id; // of the request this answers
    aka_dsp_tags_t tags;
} answer;

uint32_t aka_dsp_lookup_ask(const char *path)
{
    aka_dsp_port_shared_lock();
    const uint32_t id = request.id + 1 != 0 ? request.id + 1 : 1;
    request.id = id;
    strlcpy(request.path, path, sizeof(request.path));
    aka_dsp_port_shared_unlock();
    aka_dsp_port_lookup_post();
    return id;
}

static bool answered(uint32_t id, aka_dsp_tags_t *out)
{
    aka_dsp_port_shared_lock();
    const bool there = answer.id == id;
    if (there) {
        *out = answer.tags;
    }
    aka_dsp_port_shared_unlock();
    return there;
}

bool aka_dsp_lookup_take(uint32_t id, uint32_t wait_ms, aka_dsp_tags_t *out)
{
    const int64_t end = aka_dsp_port_now_us() + (int64_t)wait_ms * US_PER_MS;
    while (!answered(id, out)) {
        const int64_t left = end - aka_dsp_port_now_us();
        // A signal may be the late one of an earlier request: look again.
        if (left <= 0
            || !aka_dsp_port_lookup_wait((uint32_t)((left + US_PER_MS - 1) / US_PER_MS))) {
            return answered(id, out);
        }
    }
    return true;
}

void aka_dsp_lookup_serve(void)
{
    static char path[AKA_QUEUE_PATH_MAX]; // of the one task that serves
    static aka_tags_t tags;

    aka_dsp_port_shared_lock();
    const uint32_t id = request.id;
    const bool wanted = id != answer.id;
    if (wanted) {
        strlcpy(path, request.path, sizeof(path));
    }
    aka_dsp_port_shared_unlock();
    if (!wanted) {
        return;
    }
    // A file whose tags cannot be read counts as one without.
    const bool read = aka_tags_read(path, &tags) == ESP_OK;
    const aka_dsp_tags_t found = {
        .track = read ? tags.track_gain : (aka_tags_gain_t){0},
        .album = read ? tags.album_gain : (aka_tags_gain_t){0},
    };
    aka_dsp_port_shared_lock();
    answer.id = id;
    answer.tags = found;
    aka_dsp_port_shared_unlock();
    aka_dsp_port_lookup_done();
}

void aka_dsp_lookup_reset(void)
{
    aka_dsp_port_shared_lock();
    request.id = 0;
    request.path[0] = '\0';
    answer.id = 0;
    answer.tags = (aka_dsp_tags_t){0};
    aka_dsp_port_shared_unlock();
}
