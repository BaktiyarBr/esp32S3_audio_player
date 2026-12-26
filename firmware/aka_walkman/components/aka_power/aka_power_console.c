// The batt and power console commands.
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_power.h"

static const char *state_name(aka_charge_state_t state)
{
    switch (state) {
    case AKA_CHARGE_CHARGING:
        return "charging";
    case AKA_CHARGE_DISCHARGING:
        return "discharging";
    case AKA_CHARGE_FULL:
        return "full";
    case AKA_CHARGE_UNKNOWN:
        break;
    }
    return "unknown";
}

static esp_err_t cmd_batt(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        return aka_console_fail("usage: batt");
    }
    const aka_power_status_t status = aka_power_status();
    printf("power: soc=%d mv=%u rate=%.1f state=%s\n", status.soc_percent,
           (unsigned)status.millivolts, (double)status.rate_percent_per_h,
           state_name(status.state));
    return ESP_OK;
}

static esp_err_t cmd_power(int argc, char **argv)
{
    const bool off = argc >= 2 && strcmp(argv[1], "off") == 0;
    const bool dry_run = argc == 3 && strcmp(argv[2], "dry") == 0;
    // Anything unexpected must not cut the power.
    if (!off || (argc != 2 && !dry_run)) {
        return aka_console_fail("usage: power off [dry]");
    }
    return aka_power_off(dry_run);
}

AKA_CONSOLE_CMD(batt, "battery charge, voltage, rate and charge state", cmd_batt);
AKA_CONSOLE_CMD(power, "power off [dry]: shut down and cut the power", cmd_power);
