// Diagnostics: the self-test, the system information, the crash log, the task
// watchdog and the recovery from audio faults. All of it runs by itself; what is
// here is for the system information screen.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_DIAG_UNKNOWN (-1)
#define AKA_DIAG_SYSINFO_ROWS 9
#define AKA_DIAG_ROW_BYTES 24 // a 4x6 row holds 21 characters

typedef struct {
    char fw[32];      // firmware version
    char built[24];   // build date and time
    uint8_t chip_major;
    uint8_t chip_minor;
    uint32_t flash_mb;
    uint32_t psram_mb;
    int32_t sd_free_mb; // or AKA_DIAG_UNKNOWN
    int32_t batt_mv;    // or AKA_DIAG_UNKNOWN
    int32_t batt_pct;   // or AKA_DIAG_UNKNOWN
    uint32_t uptime_s;
    char codec[24]; // of what the active session has loaded, else "none"
    bool dac_on;
    int rate;
    int bits;
    float volume_db;
    const char *gain; // "low", "mid" or "high"
    bool headphones;
} aka_diag_sysinfo_t;

// While `changed` is not NULL, the information is read again every second in the
// diagnostics task and `changed` is called from there after each reading. It
// returns at once.
void aka_diag_sysinfo_watch(void (*changed)(void));

// The last reading; false before the first one.
bool aka_diag_sysinfo_get(aka_diag_sysinfo_t *out);

// Row `row` of the screen, at most 20 characters. False past the last row.
bool aka_diag_sysinfo_row(const aka_diag_sysinfo_t *info, int row, char *out, size_t size);
