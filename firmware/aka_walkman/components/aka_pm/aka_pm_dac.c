// Powering the idle DAC down and up again. Plain C, tested on the host.
//
// Init leaves the DAC at -30 dB with the headphone amplifier off. Volume, gain
// and DoP are put back before this returns, so before any sound; if one of them
// cannot be, the DAC goes off again rather than play louder than it was.
//
// While it is down a volume change is accepted and remembered by aka_dsp, which
// restores its value in aka_cs43131_init.
#include <math.h>
#include <stdatomic.h>

#include "aka_dsp.h"
#include "aka_pm_priv.h"
#include "esp_log.h"

#define STEPS_PER_DB 2.0f

esp_err_t __real_aka_cs43131_set_volume_db(float db);
// Past aka_settings' wrap: a gain chosen while the DAC was down is still the one
// wanted, and aka_settings puts it on before the next stream.
esp_err_t __real_aka_cs43131_set_gain(aka_cs43131_gain_t profile);

static const char *TAG = "cs43131";

static atomic_bool down;           // aka_pm powered it down
static atomic_bool volume_changed; // since then, by another task
static atomic_bool output_on;
static atomic_uint used_ms;
static _Atomic(void *) raiser; // the task that powers it up
static _Atomic float cap_db = AKA_CS43131_VOLUME_MAX_DB;
static aka_pm_dac_snapshot_t saved; // behind the DAC lock

void aka_pm_dac_set_cap(float db)
{
    atomic_store(&cap_db, db);
}

esp_err_t aka_pm_dac_set_volume_db(float db)
{
    const float cap = atomic_load(&cap_db);
    const float limited = isfinite(db) && db > cap ? cap : db;
    if (atomic_load(&down) && isfinite(limited)) {
        if (aka_pm_port_task() != atomic_load(&raiser)) {
            atomic_store(&volume_changed, true);
        }
        if (!aka_pm_port_dac_snapshot().on) {
            return ESP_OK;
        }
    }
    return __real_aka_cs43131_set_volume_db(limited);
}

bool aka_pm_dac_is_down(void)
{
    return atomic_load(&down) && !aka_pm_port_dac_snapshot().on;
}

void aka_pm_dac_touch(uint32_t now_ms)
{
    atomic_store(&used_ms, now_ms);
}

uint32_t aka_pm_dac_used_ms(void)
{
    return atomic_load(&used_ms);
}

void aka_pm_dac_output(bool on, uint32_t now_ms)
{
    aka_pm_dac_touch(now_ms); // first: an output that has stopped is not an idle one
    atomic_store(&output_on, on);
}

bool aka_pm_dac_output_on(void)
{
    return atomic_load(&output_on);
}

// The caller chose its moment without the DAC lock: since then the DAC may have
// been powered up, with no output running yet. The stamp is read before the
// clock, so that it is never later than now.
static bool used_lately(void)
{
    const uint32_t used = atomic_load(&used_ms);
    return aka_pm_port_now_ms() - used < AKA_PM_DAC_OFF_MS;
}

static esp_err_t down_locked(void)
{
    if (atomic_load(&output_on) || used_lately() || !aka_pm_port_dac_snapshot().on) {
        return ESP_ERR_INVALID_STATE;
    }
    // From here on a change of the volume counts as one to keep.
    atomic_store(&volume_changed, false);
    atomic_store(&down, true);
    saved = aka_pm_port_dac_snapshot();
    const esp_err_t err = aka_cs43131_power_down(); // off even after an error
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "power down rc=%s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "power down");
    return err;
}

esp_err_t aka_pm_dac_down(void)
{
    aka_pm_port_dac_lock();
    const esp_err_t err = down_locked();
    aka_pm_port_dac_unlock();
    return err;
}

// The volume that goes back on: what was chosen meanwhile, else what it was.
static float wanted_db(void)
{
    const float db = atomic_load(&volume_changed)
                         ? aka_dsp_volume_db(aka_dsp_volume())
                         : -(float)saved.volume_steps / STEPS_PER_DB;
    const float cap = atomic_load(&cap_db);
    return db > cap ? cap : db;
}

static esp_err_t restore(void)
{
    esp_err_t err = __real_aka_cs43131_set_volume_db(wanted_db());
    if (err == ESP_OK) {
        err = __real_aka_cs43131_set_gain(saved.gain);
    }
    if (err == ESP_OK && saved.dop) {
        err = aka_cs43131_set_dop(true);
    }
    return err;
}

static esp_err_t up_locked(void)
{
    if (!atomic_load(&down)) {
        return ESP_OK;
    }
    if (aka_pm_port_dac_snapshot().on) {
        atomic_store(&down, false); // somebody else brought it up
        return ESP_OK;
    }
    atomic_store(&raiser, aka_pm_port_task());
    esp_err_t err = aka_cs43131_init();
    if (err == ESP_OK) {
        err = restore();
        if (err != ESP_OK) {
            const esp_err_t off = aka_cs43131_power_down();
            if (off != ESP_OK) {
                ESP_LOGW(TAG, "power down rc=%s", esp_err_to_name(off));
            }
        }
    }
    atomic_store(&raiser, NULL);
    if (err == ESP_OK) {
        atomic_store(&down, false);
        ESP_LOGI(TAG, "power up");
    } else {
        ESP_LOGE(TAG, "power up rc=%s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t aka_pm_dac_up(void)
{
    aka_pm_port_dac_lock();
    const esp_err_t err = up_locked();
    aka_pm_dac_touch(aka_pm_port_now_ms());
    aka_pm_port_dac_unlock();
    return err;
}
