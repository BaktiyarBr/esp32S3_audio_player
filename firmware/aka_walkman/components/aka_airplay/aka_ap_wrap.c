// What aka_airplay has to know and cannot ask for: the linker sends two calls of
// other components through here (see CMakeLists.txt).
#include <stdatomic.h>
#include <string.h>

#include "aka_ap_glue.h"
#include "aka_ap_output.h"
#include "aka_ap_wrap.h"
#include "aka_codec.h"
#include "aka_dsp.h"

#define NONE (-1)

// The player's own volume while a sender has it louder than that; else NONE.
static atomic_int own_level = NONE;

// ---------------- the local player takes the output ----------------

// The player refuses an engine that is open, and a stream keeps it open. So the
// receiver lets go of it first: a local file always wins. It starts at the
// player's own level, not at a louder one that the sender set.
esp_err_t __real_aka_player_output_open(const aka_codec_info_t *info);
esp_err_t __wrap_aka_player_output_open(const aka_codec_info_t *info);

esp_err_t __wrap_aka_player_output_open(const aka_codec_info_t *info)
{
    const bool taken = aka_ap_output_yield();
    const int own = atomic_load(&own_level);
    if (taken && own != NONE && aka_dsp_volume() > own) {
        (void)aka_dsp_set_volume(own); // a failure is logged there
    }
    const esp_err_t err = __real_aka_player_output_open(info);
    if (taken && err == ESP_OK) {
        const aka_ap_msg_t msg = {.type = AKA_AP_MSG_LOCAL_PLAY};
        aka_ap_ctrl_post(&msg);
    } else if (taken) {
        aka_ap_output_hold(AKA_AP_HOLD_LOCAL, false); // it did not play after all
    }
    return err;
}

// ---------------- the volume that is saved ----------------

// The settings save the volume they find. What a sender turned it up to is not
// the player's own: after a reset or a flat battery, local files would start at
// the sender's level.
esp_err_t __real_aka_settings_record_int(const char *key, int32_t value);
esp_err_t __wrap_aka_settings_record_int(const char *key, int32_t value);

esp_err_t __wrap_aka_settings_record_int(const char *key, int32_t value)
{
    const int own = atomic_load(&own_level);
    if (own != NONE && value > own && strcmp(key, "volume") == 0) {
        value = own;
    }
    return __real_aka_settings_record_int(key, value);
}

void aka_ap_wrap_volume(int present, int own)
{
    atomic_store(&own_level, present > own ? own : NONE);
}
