// The plug logic on the board: the DAC, the settings, the player. All of it runs
// in the headphones task (aka_hp_task.c).
#include <stdatomic.h>
#include <string.h>

#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
#include "aka_audio.h"
#include "aka_cs43131.h"
#include "aka_dsp.h"
#include "aka_hp_port.h"
#include "aka_hp_port_idf.h"
#include "aka_hp_wake.h"
#include "aka_player.h"
#include "aka_session.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define UNPLUGGED_BIT 0x20 // the DAC's debounced "nothing is in"
#define LOCAL_SOURCE "local"
#define SAFE_START_DEFAULT AKA_DSP_VOLUME_DEFAULT // -30 dB

static const char *TAG = "hp";

// On by default. Off, the `gain` setting of aka_settings is the gain.
AKA_SETTING(gain_auto, BOOL, 1, 0, 1, 0);
// New headphones start no louder than this; it can only be set quieter.
AKA_SETTING(start_vol, INT, SAFE_START_DEFAULT, 0, SAFE_START_DEFAULT, 0);
AKA_SETTING_ITEM(gain_auto, "Auto gain", 31); // below "Gain"

aka_hp_read_t aka_hp_port_read(void)
{
    bool present = false;
    uint8_t status = 0;
    // What aka_cs43131_hp_present() reads, with the raw status: its `false` also
    // covers the debounce time after a power-up, which is not a removal.
    if (cs43131_hp_status(&present, &status) != ESP_OK) {
        return AKA_HP_READ_OFF;
    }
    if (present) {
        return AKA_HP_READ_PRESENT;
    }
    return status & UNPLUGGED_BIT ? AKA_HP_READ_ABSENT : AKA_HP_READ_UNKNOWN;
}

// The driver has no getters.
static cs43131_state_t dac_now(void)
{
    aka_cs43131_port_lock();
    const cs43131_state_t dac = cs43131_state;
    aka_cs43131_port_unlock();
    return dac;
}

bool aka_hp_port_waking(void)
{
    return aka_hp_task_waking();
}

bool aka_hp_port_abandoned(void)
{
    // Also over a command that was running when the caller gave up.
    return aka_hp_task_wake_abandoned() || aka_hp_task_missed_pending();
}

bool aka_hp_port_wake_missed(void)
{
    return aka_hp_task_take_missed();
}

void aka_hp_port_wait_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

esp_err_t aka_hp_port_measure_load(float *ohm)
{
    // Sound may be running by now: the measurement and the DoP switch below
    // would break into it.
    if (aka_hp_task_wake_abandoned()) {
        return ESP_ERR_INVALID_STATE;
    }
    // A wake puts a DSD stream's DoP mode back before the check: measured as
    // for PCM, with the amplifier off either way.
    const bool dop = aka_hp_task_waking() && dac_now().dop;
    esp_err_t err = dop ? aka_cs43131_set_dop(false) : ESP_OK;
    if (err == ESP_OK) {
        err = aka_cs43131_measure_load(ohm);
    }
    if (dop) {
        const esp_err_t back = aka_cs43131_set_dop(true);
        if (back != ESP_OK) {
            ESP_LOGW(TAG, "dop not restored rc=%s", esp_err_to_name(back));
        }
    }
    return err;
}

bool aka_hp_port_gain_now(aka_cs43131_gain_t *out)
{
    const cs43131_state_t dac = dac_now();
    *out = dac.gain;
    return dac.on;
}

esp_err_t aka_hp_port_set_gain(aka_cs43131_gain_t gain)
{
    // Sound may have started without us: only downwards.
    const bool raise = gain != AKA_CS43131_GAIN_LOW;
    if (raise && aka_hp_port_abandoned()) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = aka_cs43131_set_gain(gain);
    // Given up on while we wrote: whoever gave up may have set low before us.
    if (raise && aka_hp_port_abandoned()) {
        (void)aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW); // logged by the driver
        return ESP_ERR_INVALID_STATE;
    }
    return err;
}

static int setting(const char *key, int fallback)
{
    int32_t value = 0;
    return aka_settings_get_int(key, &value) == ESP_OK ? (int)value : fallback;
}

int aka_hp_port_start_volume(void)
{
    return setting("start_vol", SAFE_START_DEFAULT);
}

int aka_hp_port_volume(void)
{
    return aka_dsp_volume();
}

esp_err_t aka_hp_port_set_volume(int volume)
{
    return aka_dsp_set_volume(volume);
}

bool aka_hp_port_auto(void)
{
    return setting("gain_auto", 1) != 0;
}

aka_cs43131_gain_t aka_hp_port_manual_gain(void)
{
    return (aka_cs43131_gain_t)setting("gain", AKA_CS43131_GAIN_LOW);
}

void aka_hp_port_toast(const char *text)
{
    const esp_err_t err = aka_ui_toast(text);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "toast rc=%s", esp_err_to_name(err));
    }
}

// ---------------- pause and resume ----------------

typedef enum {
    HELD_NOTHING,
    HELD_PLAYER, // the local player was paused
    HELD_ENGINE, // another writer of the audio engine was held
} held_t;

static held_t held;
static unsigned held_at; // `user_moves` when we paused
static atomic_uint user_moves;

void aka_hp_port_user_moved(void)
{
    atomic_fetch_add(&user_moves, 1);
}

static aka_session_state_t local_state(void)
{
    static aka_session_info_t info; // this task only; too big for its stack
    if (aka_session_info(&info) != ESP_OK || strcmp(info.source, LOCAL_SOURCE) != 0) {
        return AKA_SESSION_STOPPED;
    }
    return info.state;
}

// Sound is coming out of the DAC, whoever sends it.
static bool audible(void)
{
    const cs43131_state_t dac = dac_now();
    return dac.on && dac.output_on && !dac.muted && aka_audio_is_open();
}

bool aka_hp_port_playing(void)
{
    return local_state() == AKA_SESSION_PLAYING;
}

bool aka_hp_port_pause(void)
{
    // Nothing is heard while the DAC wakes, and the player is waiting for us.
    if (aka_hp_task_waking()) {
        return false;
    }
    const aka_session_state_t state = local_state();
    // Held by us already: who took that hold is the one to let it go.
    if (held == HELD_ENGINE && held_at == atomic_load(&user_moves)
        && state != AKA_SESSION_PLAYING) {
        return false;
    }
    if (state == AKA_SESSION_PLAYING) {
        const esp_err_t err = aka_player_pause();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "pause rc=%s", esp_err_to_name(err));
            return false;
        }
        held = HELD_PLAYER;
    } else if (state != AKA_SESSION_PAUSED && audible()) {
        const esp_err_t err = aka_audio_pause(true);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "hold rc=%s", esp_err_to_name(err));
            return false;
        }
        held = HELD_ENGINE;
    } else {
        return false;
    }
    held_at = atomic_load(&user_moves);
    return true;
}

void aka_hp_port_resume(void)
{
    const held_t what = held;
    held = HELD_NOTHING;
    esp_err_t err = ESP_OK;
    // Started or stopped since: it is the user's again.
    if (what == HELD_PLAYER && held_at == atomic_load(&user_moves)
        && local_state() == AKA_SESSION_PAUSED) {
        err = aka_player_resume();
    } else if (what == HELD_ENGINE && aka_audio_is_open()) {
        err = aka_audio_pause(false);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "resume rc=%s", esp_err_to_name(err));
    }
}
