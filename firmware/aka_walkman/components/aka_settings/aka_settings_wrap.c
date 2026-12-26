// What aka_settings has to know and cannot ask for: the linker sends these
// calls of other components through here (see CMakeLists.txt).
#include <stdatomic.h>

#include "aka_cs43131.h"
#include "aka_player.h"
#include "aka_player_report.h"
#include "aka_settings_builtin.h"
#include "aka_settings_priv.h"

// ---------------- the track that starts ----------------

// The player calls this once for every track it starts.
void __real_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec);
void __wrap_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec);

void __wrap_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec)
{
    __real_aka_player_report_describe(info, entry, given, hint, codec);
    aka_settings_track_started(entry, given == NULL);
}

// ---------------- gapless ----------------

esp_err_t __real_aka_player_set_gapless(bool on);
esp_err_t __wrap_aka_player_set_gapless(bool on);

esp_err_t __wrap_aka_player_set_gapless(bool on)
{
    const esp_err_t err = __real_aka_player_set_gapless(on);
    if (err == ESP_OK) {
        aka_settings_gapless_was(on);
    }
    return err;
}

// ---------------- gain ----------------

// A DAC that is powered up again starts at high gain, which may be far louder
// than what was chosen. The last gain that was set goes back on before the
// format of the next stream, that is, before any sound.
#define NO_GAIN (-1)

static atomic_int wanted_gain = NO_GAIN;

esp_err_t __real_aka_cs43131_set_gain(aka_cs43131_gain_t profile);
esp_err_t __wrap_aka_cs43131_set_gain(aka_cs43131_gain_t profile);
esp_err_t __real_aka_cs43131_set_format(int rate, int bits);
esp_err_t __wrap_aka_cs43131_set_format(int rate, int bits);

esp_err_t __wrap_aka_cs43131_set_gain(aka_cs43131_gain_t profile)
{
    const esp_err_t err = __real_aka_cs43131_set_gain(profile);
    if (err != ESP_ERR_INVALID_ARG) {
        atomic_store(&wanted_gain, (int)profile);
    }
    return err;
}

esp_err_t __wrap_aka_cs43131_set_format(int rate, int bits)
{
    const int gain = atomic_load(&wanted_gain);
    if (gain != NO_GAIN) {
        const esp_err_t err = __real_aka_cs43131_set_gain((aka_cs43131_gain_t)gain);
        if (err != ESP_OK) {
            return err; // no stream on a DAC that may be louder than wanted
        }
    }
    return __real_aka_cs43131_set_format(rate, bits);
}
