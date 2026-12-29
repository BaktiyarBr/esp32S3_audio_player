// The two places where the samples are changed. Plain C, tested on the host.
//
// ReplayGain is the player's transform: it runs in the player task and sees
// every track from its first frame.
// The equaliser is the engine's process hook: it runs in the feed task on core
// 1 and never allocates, blocks or logs.
#include <math.h>
#include <stdatomic.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_dsp_port.h"
#include "aka_dsp_priv.h"
#include "aka_dsp_rg.h"
#include "aka_player.h"
#include "esp_log.h"

#define US_PER_S 1000000u
#define LOOKUP_WAIT_MS 250 // less than what is buffered at a gapless join
#define WAITING_DB (-20.0f)
#define LATE_RAMP_PER_S 10 // tags that come late ramp in over 1/10 s

// ---------------- ReplayGain ----------------

// Used by the player task only.
static struct {
    uint32_t track; // the player's number of the last one seen, 0: none
    uint32_t asked; // the lookup of its tags, 0: not asked for
    bool known;     // and whether `tags` holds them
    aka_dsp_tags_t tags;
    aka_dsp_rg_mode_t mode; // what `gain` is set for
    float preamp_db;
    aka_dsp_gain_t gain;
} rg;

// The gain while the tags are still being read: low enough for any track.
static float waiting_gain(float preamp_db)
{
    ESP_LOGW(AKA_DSP_TAG, "rg late");
    return powf(10.0f, (WAITING_DB + fminf(preamp_db, 0.0f)) / 20.0f);
}

static float wanted_gain(const aka_dsp_shared_t *now, const char *path)
{
    if (now->rg_mode == AKA_DSP_RG_OFF || path == NULL) {
        return 1.0f; // a byte source has no tags to go by
    }
    if (!rg.known) {
        return waiting_gain(now->rg_preamp_db);
    }
    const aka_dsp_rg_t result = aka_dsp_rg_gain(now->rg_mode, now->rg_preamp_db, &rg.tags.track,
                                                &rg.tags.album);
    static const char *const SOURCES[] = {
        [AKA_DSP_RG_FROM_NONE] = "none",
        [AKA_DSP_RG_FROM_TRACK] = "track",
        [AKA_DSP_RG_FROM_ALBUM] = "album",
    };
    ESP_LOGI(AKA_DSP_TAG, "rg gain_db=%.2f source=%s", (double)result.db, SOURCES[result.source]);
    if (result.limited) {
        ESP_LOGI(AKA_DSP_TAG, "rg limited");
    }
    return result.gain;
}

// Asks for the tags of the track at `path`, or looks whether they are there.
// True if they arrived after the track had begun without them.
static bool fetch_tags(const char *path)
{
    const bool first = rg.asked == 0;
    if (first) {
        rg.asked = aka_dsp_lookup_ask(path);
    }
    rg.known = aka_dsp_lookup_take(rg.asked, first ? LOOKUP_WAIT_MS : 0, &rg.tags);
    return rg.known && !first;
}

// Sets the gain for the frames of this call, if anything it depends on is new.
static void follow_track(const aka_dsp_shared_t *now)
{
    uint32_t track = 0;
    const char *path = aka_player_transform_path(&track);
    const bool new_track = track != rg.track;
    if (new_track) {
        rg.track = track;
        rg.asked = 0;
        rg.known = false;
    }
    bool late = false;
    if (now->rg_mode != AKA_DSP_RG_OFF && path != NULL && !rg.known) {
        late = fetch_tags(path);
    }
    if (!new_track && !late && now->rg_mode == rg.mode && now->rg_preamp_db == rg.preamp_db) {
        return;
    }
    rg.mode = now->rg_mode;
    rg.preamp_db = now->rg_preamp_db;
    // A new track starts at its own gain, to the frame; anything else ramps.
    uint32_t ramp = new_track ? 0 : now->rate / AKA_DSP_RAMP_PER_S;
    ramp = late ? now->rate / LATE_RAMP_PER_S : ramp;
    aka_dsp_gain_set(&rg.gain, wanted_gain(now, path), ramp);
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
    follow_track(&now);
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

// A change of ReplayGain counts as one too; it must not touch the filters.
static bool filters_have(const aka_dsp_shared_t *now)
{
    if (now->eq_active != eq.filters.running || eq.filters.stopping) {
        return false;
    }
    for (size_t i = 0; now->eq_active && i < AKA_DSP_BANDS; i++) {
        if (memcmp(&now->coefs[i], &eq.filters.section[i].target, sizeof(now->coefs[i])) != 0) {
            return false;
        }
    }
    return true;
}

static void follow_settings(const aka_dsp_shared_t *now)
{
    const bool restart = now->eq_restarts != eq.restarts;
    // After silence a ramp would only put the old setting on the new sound.
    const bool at_once = restart || aka_audio_block_fades_in();
    const bool cut_off = at_once && eq.filters.ramp_left > 0; // a ramp from before
    const bool changed = now->eq_changes != eq.changes && !filters_have(now);
    eq.changes = now->eq_changes;
    if (!restart && !changed && !cut_off) {
        return;
    }
    eq.restarts = now->eq_restarts;
    if (restart) { // the figures of another rate say nothing
        eq.busy_us = 0;
        eq.frames = 0;
        atomic_store(&cpu_pct, 0);
    }
    aka_dsp_eq_set(&eq.filters, now->eq_active ? now->coefs : NULL,
                   at_once ? 0 : now->rate / AKA_DSP_RAMP_PER_S);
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
    aka_dsp_lookup_reset();
    memset(&eq, 0, sizeof(eq));
    aka_dsp_eq_init(&eq.filters);
    atomic_store(&cpu_pct, 0);
}
