// Parts of aka_diag that only this component and its tests use. The files that
// touch hardware are aka_diag_port.c, aka_diag_coredump.c, aka_diag_wdt.c and
// aka_diag_wraps.c; the rest is plain C, tested on the host, and reaches the
// firmware only through the aka_diag_port_* functions.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_diag.h"
#include "aka_power.h"
#include "esp_err.h"

// ---------------- self-test (aka_diag_selftest.c) ----------------

#define AKA_DIAG_LINE_BYTES 192
#define AKA_DIAG_DAC_ID 0x43131u

typedef enum {
    AKA_DIAG_SD,
    AKA_DIAG_DAC,
    AKA_DIAG_GAUGE,
    AKA_DIAG_CHARGER,
    AKA_DIAG_LCD,
    AKA_DIAG_PSRAM,
    AKA_DIAG_ITEMS,
} aka_diag_item_t;

typedef enum {
    AKA_DIAG_OK,
    AKA_DIAG_NA, // cannot be run, e.g. no battery: not a failure
    AKA_DIAG_FAIL,
} aka_diag_state_t;

typedef struct {
    aka_diag_state_t state;
    const char *reason; // of a failure, a string that stays
} aka_diag_check_t;

typedef struct {
    aka_diag_check_t check[AKA_DIAG_ITEMS];
} aka_diag_report_t;

aka_diag_report_t aka_diag_selftest_run(void);
// "sd=ok dac=ok gauge=n/a charger=n/a lcd=ok psram=FAIL:bit error"
void aka_diag_selftest_format(const aka_diag_report_t *report, char *out, size_t size);
// The error screen code of the first failing item, or NULL if nothing failed.
const char *aka_diag_selftest_code(const aka_diag_report_t *report);

// Writes a walking one through `count` words. `sync` must make the words come
// from the memory again, not from a cache. False if one did not read back.
typedef bool (*aka_diag_sync_fn)(void *ctx, volatile uint32_t *words, size_t count);
bool aka_diag_walking_bit(volatile uint32_t *words, size_t count, aka_diag_sync_fn sync,
                          void *ctx);

// Hardware (aka_diag_port.c)
esp_err_t aka_diag_port_sd(void);             // ESP_OK: a card is mounted
esp_err_t aka_diag_port_dac_id(uint32_t *id); // ESP_ERR_INVALID_STATE: DAC off
aka_power_status_t aka_diag_port_power(void); // waits for the first reading
esp_err_t aka_diag_port_lcd(void);
// ESP_ERR_NO_MEM: no buffer; ESP_ERR_INVALID_RESPONSE: a bit was wrong.
esp_err_t aka_diag_port_psram(void);

// ---------------- recovery (aka_diag_recover.c) ----------------

#define AKA_DIAG_RECOVER_WINDOW_MS 30000

typedef struct {
    bool failed; // there has been a fault
    uint32_t failed_ms;
    bool acted; // and what was done about it ended at
    uint32_t done_ms;
} aka_diag_recover_t;

// One audio fault, raised at `fault_ms`. The first one restarts the audio, a
// second one within 30 s (a failed restart is one) stops it and shows E02.
// Faults raised before the last handling ended are old news and are ignored.
aka_diag_recover_t aka_diag_recover(aka_diag_recover_t state, uint32_t fault_ms);

// Hardware (aka_diag_port.c)
esp_err_t aka_diag_port_restart(void);
void aka_diag_port_stop(void);
void aka_diag_port_show_error(const char *code);
uint32_t aka_diag_port_now_ms(void);

// ---------------- crash files (aka_diag_crashfile.c) ----------------

#define AKA_DIAG_CRASH_KEEP 5
#define AKA_DIAG_BT_MAX 16
#define AKA_DIAG_REASON_BYTES 96
#define AKA_DIAG_UPTIME_UNKNOWN UINT32_MAX

typedef struct {
    char reason[AKA_DIAG_REASON_BYTES];
    char task[20];
    uint32_t pc;
    uint32_t vaddr;
    bool has_vaddr;
    uint32_t backtrace[AKA_DIAG_BT_MAX];
    uint32_t depth;
    bool corrupted;
    uint32_t uptime_s; // or AKA_DIAG_UPTIME_UNKNOWN
    char fw[32];
    char elf[20]; // start of the SHA256 of the crashed program
} aka_diag_crash_t;

// The name the panic handler gives an Xtensa exception cause.
const char *aka_diag_cause_name(uint32_t cause);
// The text of a crash file. Returns its length, at most size - 1.
size_t aka_diag_crash_format(const aka_diag_crash_t *crash, uint32_t number, char *out,
                             size_t size);
// Writes `<dir>/crash-<n>.txt` with the next number and keeps the newest
// AKA_DIAG_CRASH_KEEP files. Creates `dir`. Returns the number, or 0 if the
// file could not be written.
uint32_t aka_diag_crash_save(const char *dir, const aka_diag_crash_t *crash);
// The numbers of the newest `max` crash files, oldest first. Returns how many.
size_t aka_diag_crash_numbers(const char *dir, uint32_t *out, size_t max);
// The reason line of a crash file; "?" if it cannot be read.
void aka_diag_crash_reason(const char *dir, uint32_t number, char *out, size_t size);
void aka_diag_crash_path(const char *dir, uint32_t number, char *out, size_t size);

// ---------------- what is kept over a reset (aka_diag_record.c) ----------------

#define AKA_DIAG_RECORD_MAGIC 0xAD1A6002u
#define AKA_DIAG_TASK_BYTES 16

// What the watchdog knows of the task that stalled. The core dump of a restart
// that the watchdog's interrupt asked for does not show that task.
typedef struct {
    char task[AKA_DIAG_TASK_BYTES]; // empty: the watchdog did not fire
    bool in_dump; // it was made to crash itself: the dump's backtrace is its own
    uint32_t depth;
    uint32_t backtrace[AKA_DIAG_BT_MAX];
} aka_diag_stall_t;

typedef struct {
    uint32_t magic; // AKA_DIAG_RECORD_MAGIC if the rest holds something
    uint32_t uptime_s;
    char fw[32];
    char elf[20];
    aka_diag_stall_t stall;
} aka_diag_record_t;

typedef struct {
    aka_diag_record_t current; // of the run going on
    aka_diag_record_t crashed; // of the run that left the core dump
} aka_diag_records_t;

// At boot. `have_dump`: there is a core dump; `after_crash`: this boot follows
// a panic or a watchdog reset. `now` describes the run that starts.
aka_diag_records_t aka_diag_records_boot(aka_diag_records_t before, bool have_dump,
                                         bool after_crash, const aka_diag_record_t *now);

// Puts the stalled task's name, and its backtrace if the dump has not got it,
// over what the core dump says.
void aka_diag_crash_apply_stall(aka_diag_crash_t *crash, const aka_diag_stall_t *stall);

// ---------------- system information (aka_diag_sysinfo.c) ----------------

#define AKA_DIAG_SYSINFO_LINES 11

// Line `index` of `sysinfo`, "sysinfo: key=value". False past the last one.
bool aka_diag_sysinfo_line(const aka_diag_sysinfo_t *info, int index, char *out, size_t size);

// The free space of the mounted card in MB, or AKA_DIAG_UNKNOWN. Only until a
// card has been measured can a reading be slow, and only then does the watchdog
// wait longer: each such change starts its time anew. A card that fails a few
// times is left alone. One caller at a time.
int32_t aka_diag_free_space_mb(void);
// Another card: its first reading is still to come.
void aka_diag_free_space_new_card(void);

// Hardware (aka_diag_port.c)
void aka_diag_port_sysinfo(aka_diag_sysinfo_t *out);
esp_err_t aka_diag_port_free_bytes(uint64_t *out);

// ---------------- watchdog (aka_diag_culprit.c, aka_diag_wdt.c) ----------------

#define AKA_DIAG_WDT_MARGIN_MS 1000

typedef struct {
    const char *name;
    bool watched;
    bool running;     // on one of the cores right now
    uint32_t beat_ms; // the last sign of life
} aka_diag_beat_t;

// Which watched task has been silent for the watchdog time; NULL if none has
// (the watchdog fired for something else). One that is running comes first: it
// is the one that keeps the others from running. Else the longest silent.
const char *aka_diag_wdt_culprit(const aka_diag_beat_t *beats, size_t count, uint32_t now_ms,
                                 uint32_t timeout_ms);

// ---------------- the rest (aka_diag_port.c, aka_diag_coredump.c) ----------------

#define AKA_DIAG_CRASH_DIR "/sdcard/.aka"

// Runs the self-test, logs the line and shows the error screen if one failed.
void aka_diag_selftest_show(void);
// What the display driver said about the last frame it was asked to send.
bool aka_diag_lcd_result(esp_err_t *out);

// Reads and updates the records at boot and starts counting the uptime.
void aka_diag_coredump_boot(void);
// There is a core dump that no file has been written for.
bool aka_diag_coredump_pending(void);
// Writes the pending core dump's summary to a crash file and erases the dump.
// ESP_OK once the file is written.
esp_err_t aka_diag_coredump_save(const char *dir);
// Where the watchdog notes the stalled task, kept over the restart.
aka_diag_stall_t *aka_diag_coredump_stall(void);

// While `on`, the watchdog waits much longer: for one long wait that is no
// stall. The calls do not nest. (aka_diag_wdt.c)
void aka_diag_wdt_allow_long(bool on);
