// The system information as console lines and as screen rows. Plain C, tested on
// the host.
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>

#include "aka_diag_priv.h"

#define ROW_CHARS 20 // 4x6 characters left of the scrollbar
#define BYTES_PER_MB (1024 * 1024)
#define SPACE_TRIES 3

static atomic_bool card_measured; // FatFs keeps the count from then on
static atomic_int card_failures;  // readings of it that have failed

void aka_diag_free_space_new_card(void)
{
    atomic_store(&card_measured, false);
    atomic_store(&card_failures, 0);
}

// The first reading of a FAT32 card without a stored count walks the whole
// table with the volume locked. A task that waits for the volume is not stuck,
// so the watchdog waits longer meanwhile. (FatFs itself gives up such a wait
// after CONFIG_FATFS_TIMEOUT_MS.)
int32_t aka_diag_free_space_mb(void)
{
    const bool measured = atomic_load(&card_measured);
    if (!measured && atomic_load(&card_failures) >= SPACE_TRIES) {
        return AKA_DIAG_UNKNOWN; // each try walks the table again
    }
    uint64_t free_bytes = 0;
    if (!measured) {
        aka_diag_wdt_allow_long(true);
    }
    const esp_err_t err = aka_diag_port_free_bytes(&free_bytes);
    if (!measured) {
        aka_diag_wdt_allow_long(false);
    }
    if (err != ESP_OK) {
        atomic_fetch_add(&card_failures, 1);
        return AKA_DIAG_UNKNOWN;
    }
    atomic_store(&card_measured, true);
    return (int32_t)(free_bytes / BYTES_PER_MB);
}

static void number(char *out, size_t size, const char *key, int32_t value)
{
    if (value == AKA_DIAG_UNKNOWN) {
        snprintf(out, size, "sysinfo: %s=n/a", key);
    } else {
        snprintf(out, size, "sysinfo: %s=%" PRId32, key, value);
    }
}

static void dac_line(const aka_diag_sysinfo_t *info, char *out, size_t size)
{
    if (!info->dac_on) {
        snprintf(out, size, "sysinfo: dac=off");
        return;
    }
    snprintf(out, size, "sysinfo: dac=on rate=%d bits=%d gain=%s volume_db=%.1f hp=%s",
             info->rate, info->bits, info->gain, (double)info->volume_db,
             info->headphones ? "plugged" : "unplugged");
}

bool aka_diag_sysinfo_line(const aka_diag_sysinfo_t *info, int index, char *out, size_t size)
{
    switch (index) {
    case 0: snprintf(out, size, "sysinfo: fw=%s", info->fw); return true;
    case 1: snprintf(out, size, "sysinfo: built=%s", info->built); return true;
    case 2: number(out, size, "sd_free_mb", info->sd_free_mb); return true;
    case 3: number(out, size, "batt_mv", info->batt_mv); return true;
    case 4: number(out, size, "batt_pct", info->batt_pct); return true;
    case 5:
        snprintf(out, size, "sysinfo: chip=ESP32-S3 rev=%u.%u", info->chip_major,
                 info->chip_minor);
        return true;
    case 6: snprintf(out, size, "sysinfo: flash_mb=%" PRIu32, info->flash_mb); return true;
    case 7: snprintf(out, size, "sysinfo: psram_mb=%" PRIu32, info->psram_mb); return true;
    case 8: snprintf(out, size, "sysinfo: uptime_s=%" PRIu32, info->uptime_s); return true;
    case 9: snprintf(out, size, "sysinfo: codec=%s", info->codec); return true;
    case 10: dac_line(info, out, size); return true;
    default: return false;
    }
}

static void battery_row(const aka_diag_sysinfo_t *info, char *out, size_t size)
{
    if (info->batt_mv == AKA_DIAG_UNKNOWN) {
        snprintf(out, size, "Battery n/a");
    } else if (info->batt_pct == AKA_DIAG_UNKNOWN) {
        snprintf(out, size, "Battery %.2fV", info->batt_mv / 1000.0);
    } else {
        snprintf(out, size, "Battery %.2fV %" PRId32 "%%", info->batt_mv / 1000.0,
                 info->batt_pct);
    }
}

static void uptime_row(uint32_t seconds, char *out, size_t size)
{
    snprintf(out, size, "Up %" PRIu32 "h %02" PRIu32 "m %02" PRIu32 "s", seconds / 3600,
             seconds / 60 % 60, seconds % 60);
}

bool aka_diag_sysinfo_row(const aka_diag_sysinfo_t *info, int row, char *out, size_t size)
{
    char text[64];
    switch (row) {
    case 0: snprintf(text, sizeof(text), "FW %s", info->fw); break;
    case 1: snprintf(text, sizeof(text), "%s", info->built); break;
    case 2:
        if (info->sd_free_mb == AKA_DIAG_UNKNOWN) {
            snprintf(text, sizeof(text), "SD free n/a");
        } else {
            snprintf(text, sizeof(text), "SD free %" PRId32 " MB", info->sd_free_mb);
        }
        break;
    case 3: battery_row(info, text, sizeof(text)); break;
    case 4:
        snprintf(text, sizeof(text), "ESP32-S3 rev %u.%u", info->chip_major, info->chip_minor);
        break;
    case 5:
        snprintf(text, sizeof(text), "PSRAM %" PRIu32 "M fl %" PRIu32 "M", info->psram_mb,
                 info->flash_mb);
        break;
    case 6: uptime_row(info->uptime_s, text, sizeof(text)); break;
    case 7: snprintf(text, sizeof(text), "Codec %s", info->codec); break;
    case 8:
        if (info->dac_on) {
            snprintf(text, sizeof(text), "DAC %d/%d %.0fdB", info->rate, info->bits,
                     (double)info->volume_db);
        } else {
            snprintf(text, sizeof(text), "DAC off");
        }
        break;
    default: return false;
    }
    snprintf(out, size, "%.*s", ROW_CHARS, text);
    return true;
}
