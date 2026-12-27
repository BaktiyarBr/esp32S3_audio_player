// Calls of other components that the linker sends through here
// (CMakeLists.txt).
#include "aka_audio.h"
#include "aka_dsp.h"
#include "aka_hp_port_idf.h"
#include "aka_hp_sound.h"
#include "aka_player.h"

// ---------------- the preamp, ahead of the equaliser ----------------

// The engine takes one process hook, which is aka_dsp's equaliser. A profile's
// preamp has to act before it, or its boosts clip.
static aka_audio_process_fn equaliser;
static void *equaliser_ctx;

static void preamp_then_equaliser(void *ctx, int32_t *frames, size_t n)
{
    (void)ctx;
    aka_hp_preamp_apply(frames, n);
    equaliser(equaliser_ctx, frames, n);
}

esp_err_t __real_aka_audio_set_process(aka_audio_process_fn fn, void *ctx);
esp_err_t __wrap_aka_audio_set_process(aka_audio_process_fn fn, void *ctx);

esp_err_t __wrap_aka_audio_set_process(aka_audio_process_fn fn, void *ctx)
{
    if (fn == NULL) {
        return __real_aka_audio_set_process(NULL, ctx);
    }
    equaliser = fn; // set once at boot, before anything plays
    equaliser_ctx = ctx;
    return __real_aka_audio_set_process(preamp_then_equaliser, NULL);
}

// ---------------- a preamp that boosts ----------------

// It belongs to the profile's bands. When they are about to change or to be
// switched off it goes first: without them it would only make things louder.
static void drop_boost(void)
{
    if (aka_hp_preamp_db() > 0.0f) {
        aka_hp_preamp_set(0.0f);
    }
}

esp_err_t __real_aka_dsp_set_eq_preset(aka_dsp_preset_t preset);
esp_err_t __wrap_aka_dsp_set_eq_preset(aka_dsp_preset_t preset);
esp_err_t __real_aka_dsp_set_eq_band(size_t index, const aka_dsp_band_t *band);
esp_err_t __wrap_aka_dsp_set_eq_band(size_t index, const aka_dsp_band_t *band);

esp_err_t __wrap_aka_dsp_set_eq_preset(aka_dsp_preset_t preset)
{
    drop_boost();
    return __real_aka_dsp_set_eq_preset(preset);
}

esp_err_t __wrap_aka_dsp_set_eq_band(size_t index, const aka_dsp_band_t *band)
{
    drop_boost();
    return __real_aka_dsp_set_eq_band(index, band);
}

void __real_aka_dsp_set_eq_enabled(bool on);
void __wrap_aka_dsp_set_eq_enabled(bool on);

void __wrap_aka_dsp_set_eq_enabled(bool on)
{
    if (!on) {
        drop_boost();
    }
    __real_aka_dsp_set_eq_enabled(on);
}

// ---------------- a pause ----------------

// Asking a paused player to pause changes nothing and posts no event, but it
// means that our own pause is not to be undone.
esp_err_t __real_aka_player_pause(void);
esp_err_t __wrap_aka_player_pause(void);

esp_err_t __wrap_aka_player_pause(void)
{
    aka_hp_port_user_moved();
    return __real_aka_player_pause();
}
