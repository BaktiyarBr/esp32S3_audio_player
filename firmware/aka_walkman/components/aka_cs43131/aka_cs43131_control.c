// Format, volume, mute, gain and DoP.
#include <math.h>

#include "aka_cs43131_port.h"
#include "aka_cs43131_priv.h"
#include "esp_log.h"

#define STEPS_PER_DB 2

#define PCM_CTL1_PLAY 0xEC // both channels from volume A, soft ramp, auto mute
#define DSD_CTL1_PLAY 0xEC // the same choices for the DSD processor
#define CHANNELS_MUTE 0x03 // bits 1 and 0 of both registers
#define OUT_FS_SHIFT 4     // CS_REG_HP_OUTPUT

#define DSD_CTL2_PCM 0x02 // reset value: DSD off
#define DSD_CTL2_DOP 0x50 // source is the serial port, DSD on
#define DSD_SPEED_SHIFT 2
#define DSD_CTL3_MATCH_PCM 0xC0 // same full scale as PCM, high-pass on
#define RATE_DSD128 352800

static const char *TAG = "cs43131";

static esp_err_t report(const char *what, esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
    return err;
}

esp_err_t cs43131_write_volume(uint8_t steps)
{
    const cs43131_reg_t volume[] = {
        {CS_REG_PCM_VOL_B, steps},
        {CS_REG_PCM_VOL_A, steps},
        {CS_REG_DSD_VOL_B, steps},
        {CS_REG_DSD_VOL_A, steps},
    };
    return cs43131_write_list(volume, sizeof(volume) / sizeof(volume[0]));
}

esp_err_t cs43131_write_mute(bool mute)
{
    uint8_t bits = mute ? CHANNELS_MUTE : 0;
    const cs43131_reg_t path[] = {
        {CS_REG_PCM_CTL1, (uint8_t)(PCM_CTL1_PLAY | bits)},
        {CS_REG_DSD_CTL1, (uint8_t)(DSD_CTL1_PLAY | bits)},
    };
    return cs43131_write_list(path, sizeof(path) / sizeof(path[0]));
}

esp_err_t cs43131_write_gain(aka_cs43131_gain_t profile)
{
    // The profile is the OUT_FS code: 00, 01 or 10. 11 (1.73 V) is never used.
    return cs43131_write(CS_REG_HP_OUTPUT, (uint8_t)((unsigned)profile << OUT_FS_SHIFT));
}

esp_err_t cs43131_write_dsd_path(void)
{
    if (!cs43131_state.dop) {
        return cs43131_write(CS_REG_DSD_CTL2, DSD_CTL2_PCM);
    }
    uint8_t speed = cs43131_state.rate == RATE_DSD128 ? 1 : 0; // 128xFs or 64xFs
    const cs43131_reg_t dsd[] = {
        {CS_REG_DSD_CTL3, DSD_CTL3_MATCH_PCM},
        {CS_REG_DSD_CTL2, (uint8_t)(DSD_CTL2_DOP | (speed << DSD_SPEED_SHIFT))},
    };
    return cs43131_write_list(dsd, sizeof(dsd) / sizeof(dsd[0]));
}

uint8_t cs43131_volume_steps(float db)
{
    return (uint8_t)lroundf(-db * STEPS_PER_DB);
}

// Starts the output again after a change, also when an earlier attempt failed
// and left it off. After a failed format change there is no clock to start with.
static esp_err_t restart_output(void)
{
    bool start = cs43131_state.output_wanted && cs43131_state.rate != 0;
    return start ? cs43131_output_start() : ESP_OK;
}

static esp_err_t change_format(int rate, int bits)
{
    if (rate == cs43131_state.rate && bits == cs43131_state.bits && cs43131_state.output_ready) {
        return ESP_OK;
    }
    esp_err_t err = cs43131_state.output_on ? cs43131_output_stop() : ESP_OK;
    if (err == ESP_OK) {
        err = cs43131_apply_format(rate, bits);
    }
    if (err == ESP_OK) {
        cs43131_state.output_wanted = true;
        err = cs43131_output_start();
    }
    return err;
}

esp_err_t aka_cs43131_set_format(int rate, int bits)
{
    aka_cs43131_port_lock();
    esp_err_t err = ESP_OK;
    if (!cs43131_state.on) {
        err = ESP_ERR_INVALID_STATE;
    } else if (!cs43131_format_supported(rate, bits)) {
        ESP_LOGW(TAG, "unsupported format rate=%d bits=%d", rate, bits);
        err = ESP_ERR_INVALID_ARG;
    } else {
        err = report("set format", change_format(rate, bits));
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "format rate=%d bits=%d clk=%s", rate, bits,
                     cs43131_state.pll ? "pll" : "xtal");
        }
    }
    aka_cs43131_port_unlock();
    return err;
}

esp_err_t aka_cs43131_set_volume_db(float db)
{
    if (!isfinite(db)) {
        return ESP_ERR_INVALID_ARG;
    }
    float clamped = fminf(fmaxf(db, AKA_CS43131_VOLUME_MIN_DB), AKA_CS43131_VOLUME_MAX_DB);

    aka_cs43131_port_lock();
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (cs43131_state.on) {
        if (clamped != db) {
            ESP_LOGW(TAG, "volume %.1f dB clamped to %.1f dB", (double)db, (double)clamped);
        }
        uint8_t steps = cs43131_volume_steps(clamped);
        err = report("set volume", cs43131_write_volume(steps));
        if (err == ESP_OK) {
            cs43131_state.volume_steps = steps;
        }
    }
    aka_cs43131_port_unlock();
    return err;
}

static esp_err_t change_mute(bool mute)
{
    esp_err_t err = cs43131_write_mute(mute);
    if (err != ESP_OK) {
        return err;
    }
    cs43131_state.muted = mute;
    if (mute) {
        return ESP_OK;
    }
    // Unmuting means "let sound out", so the amplifier has to be on.
    cs43131_state.output_wanted = true;
    if (cs43131_state.output_ready) {
        return ESP_OK;
    }
    // A power-up that failed half way is undone first.
    err = cs43131_state.output_on ? cs43131_output_stop() : ESP_OK;
    return err == ESP_OK ? cs43131_output_start() : err;
}

esp_err_t aka_cs43131_mute(bool mute)
{
    aka_cs43131_port_lock();
    esp_err_t err = cs43131_state.on ? report("mute", change_mute(mute)) : ESP_ERR_INVALID_STATE;
    aka_cs43131_port_unlock();
    return err;
}

// OUT_FS may only change while the amplifier is off.
static esp_err_t change_gain(aka_cs43131_gain_t profile)
{
    bool settled = cs43131_state.output_ready || !cs43131_state.output_wanted;
    if (profile == cs43131_state.gain && settled) {
        return ESP_OK;
    }
    esp_err_t err = cs43131_state.output_on ? cs43131_output_stop() : ESP_OK;
    if (err == ESP_OK) {
        err = cs43131_write_gain(profile);
    }
    if (err == ESP_OK) {
        cs43131_state.gain = profile;
        err = restart_output();
    }
    return err;
}

esp_err_t aka_cs43131_set_gain(aka_cs43131_gain_t profile)
{
    if (profile != AKA_CS43131_GAIN_LOW && profile != AKA_CS43131_GAIN_MID
        && profile != AKA_CS43131_GAIN_HIGH) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_cs43131_port_lock();
    esp_err_t err = cs43131_state.on ? report("set gain", change_gain(profile))
                                     : ESP_ERR_INVALID_STATE;
    aka_cs43131_port_unlock();
    return err;
}

static esp_err_t change_dop(bool dop)
{
    if (dop == cs43131_state.dop && !cs43131_state.dop_stale) {
        return ESP_OK;
    }
    cs43131_state.dop_stale = true; // until every step has worked
    esp_err_t err = cs43131_write_mute(true);
    if (err == ESP_OK && cs43131_state.output_on) {
        err = cs43131_output_stop();
    }
    if (err == ESP_OK) {
        cs43131_state.dop = dop;
        err = cs43131_write_dsd_path();
    }
    // PCM and DSD have volume registers of their own: both get the current
    // value again while muted, so neither mode is ever heard at another one.
    if (err == ESP_OK) {
        err = cs43131_write_volume(cs43131_state.volume_steps);
    }
    if (err == ESP_OK) {
        err = restart_output();
    }
    // After a failure the DAC stays muted: it may decode the wrong format. The
    // user's own setting is kept, so that a repeat restores it.
    if (err == ESP_OK) {
        err = cs43131_write_mute(cs43131_state.muted);
    }
    cs43131_state.dop_stale = err != ESP_OK;
    return err;
}

esp_err_t aka_cs43131_set_dop(bool dop)
{
    aka_cs43131_port_lock();
    esp_err_t err = cs43131_state.on ? report("set dop", change_dop(dop)) : ESP_ERR_INVALID_STATE;
    aka_cs43131_port_unlock();
    return err;
}
