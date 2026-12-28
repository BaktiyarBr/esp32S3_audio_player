// See spk_chain.h. spk_chain_transform() runs in the player task.
#include "spk_chain.h"

#include <stdatomic.h>

#include "aka_audio.h"
#include "aka_dsp_priv.h" // TEMPORARY, see spk_chain.h
#include "aka_player.h"
#include "spk_path.h"
#include "spk_port.h"
#include "spk_stretch.h"

#define CHUNK_FRAMES 4096 // at most what one call of the player brings
#define SPEED_UNIT 100
#define US_PER_S 1000000u

static atomic_uint speed_pct = SPEED_UNIT;
static atomic_uint epoch; // counts resets
static atomic_uint cpu_pct;
static atomic_bool installed;
// Written while the stage is not installed.
static const char *card_root;
static int32_t *held; // the stretcher's input
static int32_t *gained; // what aka_dsp made of the chunk

// Used by the player task only.
static struct {
    uint32_t track; // the player's number of the file
    bool spoken;
    unsigned epoch;
    unsigned speed; // the stretcher is set up for, 0: it is not
    uint32_t rate;
    spk_stretch_t stretch;
    uint64_t busy_us;
    uint64_t frames;
} stage;

void spk_chain_set_speed(float speed)
{
    atomic_store(&speed_pct, (unsigned)(speed * SPEED_UNIT + 0.5f));
}

float spk_chain_speed(void)
{
    return (float)atomic_load(&speed_pct) / SPEED_UNIT;
}

bool spk_chain_rate_ok(void)
{
    aka_dsp_shared_t now;
    aka_dsp_shared_read(&now);
    return now.rate <= SPK_STRETCH_RATE_MAX && !(now.flags & AKA_AUDIO_BITPERFECT);
}

unsigned spk_chain_cpu_pct(void)
{
    return atomic_load(&cpu_pct);
}

bool spk_chain_installed(void)
{
    return atomic_load(&installed);
}

void spk_chain_reset(void)
{
    atomic_fetch_add(&epoch, 1);
    atomic_store(&cpu_pct, 0);
}

void spk_chain_forget(void)
{
    atomic_store(&installed, false);
    spk_chain_reset();
    stage.track = 0;
    stage.speed = 0;
}

// The file that the frames of this call come from.
static void follow_track(void)
{
    uint32_t track = 0;
    const char *path = aka_player_transform_path(&track);
    if (track == stage.track) {
        return;
    }
    stage.track = track;
    stage.spoken = path != NULL && spk_path_spoken(card_root, path);
    stage.speed = 0;
}

// Whether to stretch now; sets the stretcher up if something is new.
static bool ready(const aka_dsp_shared_t *now)
{
    follow_track();
    const unsigned speed = atomic_load(&speed_pct);
    if (!stage.spoken || speed == SPEED_UNIT || now->rate == 0 || now->rate > SPK_STRETCH_RATE_MAX
        || (now->flags & AKA_AUDIO_BITPERFECT)) {
        stage.speed = 0;
        return false;
    }
    const unsigned resets = atomic_load(&epoch);
    if (stage.speed != speed || stage.rate != now->rate || stage.epoch != resets) {
        spk_stretch_init(&stage.stretch, held, now->rate, (float)speed / SPEED_UNIT, now->bits);
        stage.speed = speed;
        stage.rate = now->rate;
        stage.epoch = resets;
        stage.busy_us = 0;
        stage.frames = 0;
    }
    return true;
}

// The time taken as a share of the time the output lasts, rounded up.
static void measure(uint64_t busy_us, size_t made)
{
    stage.busy_us += busy_us;
    stage.frames += made;
    if (stage.frames < stage.rate / 2) {
        return;
    }
    const uint64_t audio_us = stage.frames * US_PER_S / stage.rate;
    atomic_store(&cpu_pct, (unsigned)((stage.busy_us * 100 + audio_us - 1) / audio_us));
    stage.busy_us = 0;
    stage.frames = 0;
}

static size_t transform(void *ctx, const int32_t *in, size_t n, int32_t *out, size_t out_max)
{
    if (n == 0) { // the end of a track: what is held comes out
        return stage.speed != 0 && stage.epoch == atomic_load(&epoch)
                   ? spk_stretch_flush(&stage.stretch, out, out_max)
                   : 0;
    }
    aka_dsp_shared_t now;
    aka_dsp_shared_read(&now);
    if (n > CHUNK_FRAMES || !ready(&now)) {
        return aka_dsp_transform(ctx, in, n, out, out_max); // bit for bit as without us
    }
    const size_t gain = aka_dsp_transform(ctx, in, n, gained, CHUNK_FRAMES);
    const int64_t start = spk_port_now_us();
    const size_t made = spk_stretch_process(&stage.stretch, gained, gain, out, out_max);
    measure((uint64_t)(spk_port_now_us() - start), made);
    return made;
}

esp_err_t spk_chain_install(const char *root)
{
    if (held == NULL) {
        held = spk_port_alloc(SPK_STRETCH_IN_FRAMES * AKA_AUDIO_CHANNELS * sizeof(*held));
    }
    if (gained == NULL) {
        gained = spk_port_alloc(CHUNK_FRAMES * AKA_AUDIO_CHANNELS * sizeof(*gained));
    }
    if (held == NULL || gained == NULL) {
        return ESP_ERR_NO_MEM;
    }
    card_root = root;
    spk_chain_reset();
    const esp_err_t err = aka_player_set_transform(transform, NULL);
    if (err == ESP_OK) {
        atomic_store(&installed, true);
    }
    return err;
}

esp_err_t spk_chain_remove(void)
{
    const esp_err_t err = aka_player_set_transform(aka_dsp_transform, NULL);
    if (err == ESP_OK) {
        atomic_store(&installed, false);
        atomic_store(&cpu_pct, 0);
    }
    return err;
}
