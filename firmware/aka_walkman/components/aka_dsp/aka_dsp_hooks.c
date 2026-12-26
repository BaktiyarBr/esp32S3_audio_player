// The two places where the samples are changed. Plain C, tested on the host.
//
// ReplayGain is the player's transform: it runs in the player task, so it may
// read the tags, and it sees every track from its first frame.
// The equaliser is the engine's process hook: it runs in the feed task on core
// 1 and never allocates, blocks or logs.
#include <stdatomic.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_dsp_port.h"
#include "aka_dsp_priv.h"
#include "aka_dsp_rg.h"
#include "aka_queue.h"
#include "aka_tags.h"
#include "esp_log.h"

#define US_PER_S 1000000u
#define QUEUE_ATTEMPTS 3

// ---------------- ReplayGain ----------------

// Used by the player task only.
static struct {
    uint32_t streams; // the last one seen
    char path[AKA_QUEUE_PATH_MAX]; // of the track; "": not known
    bool tags_read;
    aka_tags_gain_t track;
    aka_tags_gain_t album;
    aka_dsp_rg_mode_t mode; // what `gain` is set for
    float preamp_db;
    aka_dsp_gain_t gain;
} rg;

// The queue's current entry. Index and entry are read one after the other, so a
// queue that changes in between is read again: it must not hand out a neighbour.
static bool current_entry(aka_queue_entry_t *entry)
{
    for (int attempt = 0; attempt < QUEUE_ATTEMPTS; attempt++) {
        const int index = aka_queue_current();
        if (index < 0) {
            return false;
        }
        if (aka_queue_get((size_t)index, entry) == ESP_OK && aka_queue_current() == index) {
            return true;
        }
    }
    return false;
}

// Takes note of the track that is being decoded. True if it is a new one.
//
// The player gives the transform no name. A track from the queue is the current
// entry. A file played by its own path cannot be told: it gets no gain. A
// current entry removed from the queue plays on with the gain it has.
static bool follow_track(uint32_t streams)
{
    aka_queue_entry_t entry;
    const bool queued = current_entry(&entry);
    const bool reopened = streams != rg.streams;
    if (!reopened && (!queued || strcmp(entry.path, rg.path) == 0)) {
        return false;
    }
    rg.streams = streams;
    strlcpy(rg.path, queued ? entry.path : "", sizeof(rg.path));
    rg.tags_read = false;
    return true;
}

// A file whose tags cannot be read counts as one without.
static void read_tags(void)
{
    aka_tags_t tags;
    const esp_err_t err = aka_tags_read(rg.path, &tags);
    rg.track = err == ESP_OK ? tags.track_gain : (aka_tags_gain_t){0};
    rg.album = err == ESP_OK ? tags.album_gain : (aka_tags_gain_t){0};
    rg.tags_read = true;
}

static float wanted_gain(const aka_dsp_shared_t *now)
{
    if (now->rg_mode == AKA_DSP_RG_OFF) {
        return 1.0f;
    }
    if (rg.path[0] != '\0' && !rg.tags_read) {
        read_tags();
    }
    const bool known = rg.path[0] != '\0';
    const aka_dsp_rg_t result =
        aka_dsp_rg_gain(now->rg_mode, now->rg_preamp_db, known ? &rg.track : NULL,
                        known ? &rg.album : NULL);
    static const char *const SOURCES[] = {
        [AKA_DSP_RG_FROM_NONE] = "none",
        [AKA_DSP_RG_FROM_TRACK] = "track",
        [AKA_DSP_RG_FROM_ALBUM] = "album",
    };
    ESP_LOGI(AKA_DSP_TAG, "rg gain_db=%.2f source=%s", (double)result.db,
             SOURCES[result.source]);
    if (result.limited) {
        ESP_LOGI(AKA_DSP_TAG, "rg limited");
    }
    return result.gain;
}

size_t aka_dsp_transform(void *ctx, const int32_t *in, size_t n, int32_t *out, size_t out_max)
{
    (void)ctx;
    n = n < out_max ? n : out_max;
    if (n == 0) {
        return 0; // nothing is held back
    }
    aka_dsp_shared_t now;
    aka_dsp_shared_read(&now);
    if (now.flags & AKA_AUDIO_BITPERFECT) {
        memcpy(out, in, n * AKA_AUDIO_CHANNELS * sizeof(*out));
        return n;
    }
    const bool new_track = follow_track(now.streams);
    if (new_track || now.rg_mode != rg.mode || now.rg_preamp_db != rg.preamp_db) {
        rg.mode = now.rg_mode;
        rg.preamp_db = now.rg_preamp_db;
        // A new track starts at its own gain; a new setting ramps.
        const uint32_t ramp = new_track ? 0 : now.rate / AKA_DSP_RAMP_PER_S;
        aka_dsp_gain_set(&rg.gain, wanted_gain(&now), ramp);
    }
    aka_dsp_gain_apply(&rg.gain, in, out, n, now.bits);
    return n;
}

// ---------------- equaliser ----------------

// Used by the feed task only.
static struct {
    aka_dsp_eq_t filters;
    uint32_t changes; // the last settings taken over
    uint32_t restarts;
    uint64_t busy_us; // of the second being measured
    uint64_t frames;
} eq;

static atomic_uint cpu_pct;

unsigned aka_dsp_cpu_pct(void)
{
    return atomic_load(&cpu_pct);
}

static void follow_settings(const aka_dsp_shared_t *now)
{
    const bool restart = now->eq_restarts != eq.restarts;
    if (!restart && now->eq_changes == eq.changes) {
        return;
    }
    eq.restarts = now->eq_restarts;
    eq.changes = now->eq_changes;
    if (restart) { // the figures of another rate say nothing
        eq.busy_us = 0;
        eq.frames = 0;
        atomic_store(&cpu_pct, 0);
    }
    aka_dsp_eq_set(&eq.filters, now->eq_active ? now->coefs : NULL,
                   restart ? 0 : now->rate / AKA_DSP_RAMP_PER_S);
}

// The time taken as a share of the time the audio lasts, rounded up.
static void measure(uint64_t busy_us, size_t n, uint32_t rate)
{
    eq.busy_us += busy_us;
    eq.frames += n;
    if (rate == 0 || eq.frames < rate) {
        return;
    }
    const uint64_t audio_us = eq.frames * US_PER_S / rate;
    atomic_store(&cpu_pct, (unsigned)((eq.busy_us * 100 + audio_us - 1) / audio_us));
    eq.busy_us = 0;
    eq.frames = 0;
}

void aka_dsp_process(void *ctx, int32_t *frames, size_t n)
{
    (void)ctx;
    aka_dsp_shared_t now;
    aka_dsp_shared_read(&now);
    follow_settings(&now);
    uint64_t busy_us = 0;
    if (eq.filters.running) {
        const int64_t start = aka_dsp_port_now_us();
        aka_dsp_eq_process(&eq.filters, frames, n, now.bits);
        busy_us = (uint64_t)(aka_dsp_port_now_us() - start);
    }
    measure(busy_us, n, now.rate);
}

void aka_dsp_hooks_reset(void)
{
    memset(&rg, 0, sizeof(rg));
    aka_dsp_gain_init(&rg.gain);
    memset(&eq, 0, sizeof(eq));
    aka_dsp_eq_init(&eq.filters);
    atomic_store(&cpu_pct, 0);
}
