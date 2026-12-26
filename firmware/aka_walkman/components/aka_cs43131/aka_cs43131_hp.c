// Headphone presence detect (datasheet 4.5.1) and the DC load measurement
// (datasheet 5.14.1, example 5-19). The DAC interrupt pin is not connected, so
// both poll.
#include <stddef.h>

#include "aka_cs43131_port.h"
#include "aka_cs43131_priv.h"
#include "esp_log.h"

#define HP_PLUGGED_BIT 0x40   // CS_REG_HP_STATUS
#define HP_UNPLUGGED_BIT 0x20

#define HPLOAD_OFF 0x00
#define HPLOAD_ENABLE 0x80
#define HPLOAD_START_DC 0x01
#define HPLOAD_CHANNEL_B 0x10

// CS_REG_INT_STATUS_4 bits.
#define LOAD_ERR_NO_DC 0x80
#define LOAD_ERR_UNPLUG 0x40
#define LOAD_ERR_AMP_ON 0x20
#define LOAD_ERR_RANGE 0x10
#define LOAD_DC_DONE 0x04
#define LOAD_OFF 0x02
#define LOAD_ON 0x01
#define LOAD_ERRORS (LOAD_ERR_NO_DC | LOAD_ERR_UNPLUG | LOAD_ERR_AMP_ON | LOAD_ERR_RANGE)

#define LOAD_POLL_MS 5
#define LOAD_ON_TIMEOUT_MS 200
#define LOAD_DONE_TIMEOUT_MS 2000 // ramp up, hold and ramp down take 0.5 s
#define LOAD_OFF_TIMEOUT_MS 200

#define OHM_MIN 8.0f
#define OHM_MAX 1200.0f
#define OHM_STEPS 8.0f // the result has 3 fraction bits
#define CHANNELS 2

static const char *TAG = "cs43131";

esp_err_t cs43131_read_hp(bool *present, uint8_t *status)
{
    esp_err_t err = cs43131_read(CS_REG_HP_STATUS, status);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "hp status rc=%s", esp_err_to_name(err));
        return err;
    }
    // Both bits clear is the debounce window: not plugged.
    *present = (*status & (HP_PLUGGED_BIT | HP_UNPLUGGED_BIT)) == HP_PLUGGED_BIT;
    return ESP_OK;
}

esp_err_t cs43131_hp_status(bool *present, uint8_t *status)
{
    aka_cs43131_port_lock();
    esp_err_t err = cs43131_state.on ? cs43131_read_hp(present, status) : ESP_ERR_INVALID_STATE;
    aka_cs43131_port_unlock();
    return err;
}

esp_err_t aka_cs43131_hp_present(bool *present)
{
    if (present == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    bool plugged = false;
    uint8_t status = 0;
    esp_err_t err = cs43131_hp_status(&plugged, &status);
    if (err == ESP_OK) {
        *present = plugged;
    }
    return err;
}

static esp_err_t error_of(uint8_t flags)
{
    if (flags & LOAD_ERR_UNPLUG) {
        return ESP_ERR_NOT_FOUND;
    }
    if (flags & LOAD_ERR_AMP_ON) {
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_ERR_INVALID_RESPONSE;
}

// Waits for `wanted` in the load status. Reading clears the register, so every
// error seen on the way is reported at once.
static esp_err_t wait_load(uint8_t wanted, int timeout_ms)
{
    for (int waited = 0; waited <= timeout_ms; waited += LOAD_POLL_MS) {
        uint8_t flags = 0;
        esp_err_t err = cs43131_read(CS_REG_INT_STATUS_4, &flags);
        if (err != ESP_OK) {
            return err;
        }
        if (flags & LOAD_ERRORS) {
            ESP_LOGW(TAG, "load error status=0x%02X", flags);
            return error_of(flags);
        }
        if (flags & wanted) {
            return ESP_OK;
        }
        aka_cs43131_port_delay_ms(LOAD_POLL_MS);
    }
    return ESP_ERR_TIMEOUT;
}

static esp_err_t read_ohm(float *ohm)
{
    uint8_t low = 0;
    uint8_t high = 0;
    esp_err_t err = cs43131_read(CS_REG_HPLOAD_DC_0, &low);
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_HPLOAD_DC_1, &high);
    }
    if (err == ESP_OK) {
        *ohm = (float)((high << 8) | low) / OHM_STEPS;
    }
    return err;
}

static esp_err_t switch_off_measurement(void)
{
    esp_err_t err = cs43131_write(CS_REG_HPLOAD, HPLOAD_OFF);
    if (err == ESP_OK) {
        err = wait_load(LOAD_OFF, LOAD_OFF_TIMEOUT_MS);
    }
    return err;
}

static esp_err_t measure_channel(int channel, float *ohm)
{
    uint8_t select = channel == 0 ? 0 : HPLOAD_CHANNEL_B;
    esp_err_t err = cs43131_write(CS_REG_HPLOAD, select);
    if (err == ESP_OK) {
        err = cs43131_write(CS_REG_HPLOAD, HPLOAD_ENABLE | select);
    }
    if (err == ESP_OK) {
        err = wait_load(LOAD_ON, LOAD_ON_TIMEOUT_MS);
    }
    if (err == ESP_OK) {
        err = cs43131_write(CS_REG_HPLOAD, HPLOAD_ENABLE | HPLOAD_START_DC | select);
    }
    if (err == ESP_OK) {
        err = wait_load(LOAD_DC_DONE, LOAD_DONE_TIMEOUT_MS);
    }
    if (err == ESP_OK) {
        err = read_ohm(ohm);
    }
    esp_err_t off = switch_off_measurement();
    if (err == ESP_OK) {
        err = off;
    }
    // The flag alone is not enough: a half-inserted plug reads a few ohm with
    // no error.
    if (err == ESP_OK && (*ohm < OHM_MIN || *ohm > OHM_MAX)) {
        ESP_LOGW(TAG, "load out of range ch=%c ohm=%.1f", channel == 0 ? 'a' : 'b',
                 (double)*ohm);
        err = ESP_ERR_INVALID_RESPONSE;
    }
    return err;
}

static esp_err_t run_measurement(float ohm[CHANNELS])
{
    uint8_t stale = 0;
    esp_err_t err = cs43131_read(CS_REG_INT_STATUS_4, &stale);
    if (err == ESP_OK) {
        err = cs43131_write(CS_REG_INT_MASK_4, 0x00);
    }
    for (int channel = 0; channel < CHANNELS && err == ESP_OK; channel++) {
        err = measure_channel(channel, &ohm[channel]);
    }
    // Whatever happened, the block must not stay on.
    esp_err_t off = cs43131_write(CS_REG_HPLOAD, HPLOAD_OFF);
    if (off == ESP_OK) {
        off = cs43131_write(CS_REG_INT_MASK_4, 0xFF);
    }
    return err != ESP_OK ? err : off;
}

static esp_err_t measure(float ohm[CHANNELS])
{
    if (!cs43131_state.on || (cs43131_state.output_on && !cs43131_state.muted)) {
        return ESP_ERR_INVALID_STATE;
    }
    bool present = false;
    uint8_t status = 0;
    esp_err_t err = cs43131_read_hp(&present, &status);
    if (err != ESP_OK) {
        return err;
    }
    if (!present) {
        return ESP_ERR_NOT_FOUND;
    }
    bool was_on = cs43131_state.output_on;
    err = was_on ? cs43131_output_stop() : ESP_OK;
    if (err == ESP_OK) {
        err = run_measurement(ohm);
    }
    if (was_on) {
        esp_err_t restored = cs43131_output_start();
        if (err == ESP_OK) {
            err = restored;
        }
    }
    // The refusals above are answers, not failures: only this part is logged.
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "load measurement rc=%s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t cs43131_measure_channels(float ohm[CHANNELS])
{
    aka_cs43131_port_lock();
    esp_err_t err = measure(ohm);
    aka_cs43131_port_unlock();
    return err;
}

esp_err_t aka_cs43131_measure_load(float *ohm)
{
    if (ohm == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    float channels[CHANNELS] = {0};
    esp_err_t err = cs43131_measure_channels(channels);
    if (err == ESP_OK) {
        *ohm = channels[0] < channels[1] ? channels[0] : channels[1];
    }
    return err;
}
