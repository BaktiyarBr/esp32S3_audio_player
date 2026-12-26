// Which checks there are, what their results mean and how they are told.
// Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_diag_priv.h"

static const char *const NAMES[AKA_DIAG_ITEMS] = {
    [AKA_DIAG_SD] = "sd",           [AKA_DIAG_DAC] = "dac", [AKA_DIAG_GAUGE] = "gauge",
    [AKA_DIAG_CHARGER] = "charger", [AKA_DIAG_LCD] = "lcd", [AKA_DIAG_PSRAM] = "psram",
};

// The codes of the error screens (ticket 026); an item without one is named.
static const char *const CODES[AKA_DIAG_ITEMS] = {
    [AKA_DIAG_SD] = "E01",      [AKA_DIAG_DAC] = "E02", [AKA_DIAG_GAUGE] = "GAUGE",
    [AKA_DIAG_CHARGER] = "CHARGER", [AKA_DIAG_LCD] = "LCD", [AKA_DIAG_PSRAM] = "PSRAM",
};

static aka_diag_check_t passed(void)
{
    return (aka_diag_check_t){.state = AKA_DIAG_OK};
}

static aka_diag_check_t cannot_run(void)
{
    return (aka_diag_check_t){.state = AKA_DIAG_NA};
}

static aka_diag_check_t failed(const char *reason)
{
    return (aka_diag_check_t){.state = AKA_DIAG_FAIL, .reason = reason};
}

static aka_diag_check_t check_sd(void)
{
    const esp_err_t err = aka_diag_port_sd();
    switch (err) {
    case ESP_OK: return passed();
    case ESP_ERR_NOT_FOUND: return failed("no card");
    case ESP_ERR_NOT_SUPPORTED: return failed("unsupported fs");
    default: return failed(esp_err_to_name(err));
    }
}

static aka_diag_check_t check_dac(void)
{
    uint32_t id = 0;
    const esp_err_t err = aka_diag_port_dac_id(&id);
    if (err == ESP_ERR_INVALID_STATE) {
        return failed("off");
    }
    if (err != ESP_OK) {
        return failed("no answer");
    }
    return id == AKA_DIAG_DAC_ID ? passed() : failed("wrong id");
}

// The gauge is powered by the battery: without one it does not answer.
static aka_diag_check_t check_gauge(const aka_power_status_t *power)
{
    return power->millivolts > 0 ? passed() : cannot_run();
}

// The charger has no line to the chip; its state is what the gauge sees.
static aka_diag_check_t check_charger(const aka_power_status_t *power)
{
    return power->state != AKA_CHARGE_UNKNOWN ? passed() : cannot_run();
}

static aka_diag_check_t check_lcd(void)
{
    const esp_err_t err = aka_diag_port_lcd();
    if (err == ESP_ERR_INVALID_STATE) {
        return failed("not started");
    }
    return err == ESP_OK ? passed() : failed(esp_err_to_name(err));
}

static aka_diag_check_t check_psram(void)
{
    const esp_err_t err = aka_diag_port_psram();
    if (err == ESP_ERR_NO_MEM) {
        return cannot_run();
    }
    return err == ESP_OK ? passed() : failed("bit error");
}

aka_diag_report_t aka_diag_selftest_run(void)
{
    aka_diag_report_t report;
    report.check[AKA_DIAG_SD] = check_sd();
    report.check[AKA_DIAG_DAC] = check_dac();
    const aka_power_status_t power = aka_diag_port_power();
    report.check[AKA_DIAG_GAUGE] = check_gauge(&power);
    report.check[AKA_DIAG_CHARGER] = check_charger(&power);
    report.check[AKA_DIAG_LCD] = check_lcd();
    report.check[AKA_DIAG_PSRAM] = check_psram();
    return report;
}

void aka_diag_selftest_format(const aka_diag_report_t *report, char *out, size_t size)
{
    size_t used = 0;
    if (size > 0) {
        out[0] = '\0';
    }
    for (int i = 0; i < AKA_DIAG_ITEMS && used < size; i++) {
        const aka_diag_check_t *check = &report->check[i];
        const char *space = i > 0 ? " " : "";
        int wrote = 0;
        if (check->state == AKA_DIAG_FAIL) {
            wrote = snprintf(out + used, size - used, "%s%s=FAIL:%s", space, NAMES[i],
                             check->reason);
        } else {
            wrote = snprintf(out + used, size - used, "%s%s=%s", space, NAMES[i],
                             check->state == AKA_DIAG_OK ? "ok" : "n/a");
        }
        used += wrote > 0 ? (size_t)wrote : 0;
    }
}

const char *aka_diag_selftest_code(const aka_diag_report_t *report)
{
    for (int i = 0; i < AKA_DIAG_ITEMS; i++) {
        if (report->check[i].state == AKA_DIAG_FAIL) {
            return CODES[i];
        }
    }
    return NULL;
}

bool aka_diag_walking_bit(volatile uint32_t *words, size_t count, aka_diag_sync_fn sync,
                          void *ctx)
{
    // In every pass neighbouring words hold different bits; over the 32 passes
    // every bit of every word holds a one once and a zero 31 times.
    for (uint32_t pass = 0; pass < 32; pass++) {
        for (size_t i = 0; i < count; i++) {
            words[i] = 1u << ((i + pass) % 32);
        }
        if (!sync(ctx, words, count)) {
            return false;
        }
        for (size_t i = 0; i < count; i++) {
            if (words[i] != 1u << ((i + pass) % 32)) {
                return false;
            }
        }
    }
    return true;
}
