// The core dump in its partition, and the record in RTC memory that goes with it.
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_diag_priv.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_core_dump.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#define UPTIME_PERIOD_US 1000000
#define US_PER_S 1000000
#define ELF_CHARS 16

static const char *TAG = "crash";

// Kept over every reset but a power-off; the magic tells whether it holds data.
static RTC_NOINIT_ATTR aka_diag_records_t records;

static bool have_dump(void)
{
    return esp_core_dump_image_check() == ESP_OK;
}

static bool followed_a_crash(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return true;
    default: return false;
    }
}

static void count_uptime(void *arg)
{
    (void)arg;
    records.current.uptime_s = (uint32_t)(esp_timer_get_time() / US_PER_S);
}

static aka_diag_record_t record_of_this_run(void)
{
    aka_diag_record_t record = {.magic = AKA_DIAG_RECORD_MAGIC};
    snprintf(record.fw, sizeof(record.fw), "%s", esp_app_get_description()->version);
    char elf[ELF_CHARS + 1] = {0};
    esp_app_get_elf_sha256(elf, sizeof(elf));
    snprintf(record.elf, sizeof(record.elf), "%s", elf);
    return record;
}

void aka_diag_coredump_boot(void)
{
    const aka_diag_record_t now = record_of_this_run();
    records = aka_diag_records_boot(records, have_dump(), followed_a_crash(), &now);
    static esp_timer_handle_t timer;
    const esp_timer_create_args_t args = {.callback = count_uptime, .name = "uptime"};
    esp_err_t err = esp_timer_create(&args, &timer);
    if (err == ESP_OK) {
        err = esp_timer_start_periodic(timer, UPTIME_PERIOD_US);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "uptime timer rc=%s", esp_err_to_name(err));
    }
}

aka_diag_stall_t *aka_diag_coredump_stall(void)
{
    return &records.current.stall;
}

bool aka_diag_coredump_pending(void)
{
    return have_dump();
}

// The version is known from the record, or if the program has not changed since.
static void fill_version(const esp_core_dump_summary_t *summary, aka_diag_crash_t *crash)
{
    snprintf(crash->elf, sizeof(crash->elf), "%s", (const char *)summary->app_elf_sha256);
    const size_t length = strlen(crash->elf);
    crash->uptime_s = AKA_DIAG_UPTIME_UNKNOWN;
    snprintf(crash->fw, sizeof(crash->fw), "unknown");
    const aka_diag_record_t *record = &records.crashed;
    if (record->magic == AKA_DIAG_RECORD_MAGIC && length > 0
        && strncmp(record->elf, crash->elf, length) == 0) {
        crash->uptime_s = record->uptime_s;
        snprintf(crash->fw, sizeof(crash->fw), "%.*s", (int)sizeof(record->fw) - 1, record->fw);
    } else if (length > 0 && strncmp(records.current.elf, crash->elf, length) == 0) {
        snprintf(crash->fw, sizeof(crash->fw), "%.*s", (int)sizeof(records.current.fw) - 1,
                 records.current.fw);
    }
}

// An abort leaves its message in the dump, the task watchdog's `wdt: task=`
// too; an exception leaves only its cause.
static void fill_reason(const esp_core_dump_summary_t *summary, aka_diag_crash_t *crash)
{
    if (esp_core_dump_get_panic_reason(crash->reason, sizeof(crash->reason)) == ESP_OK
        && crash->reason[0] != '\0') {
        crash->reason[strcspn(crash->reason, "\r\n")] = '\0';
        return;
    }
    snprintf(crash->reason, sizeof(crash->reason), "Guru Meditation Error: %s",
             aka_diag_cause_name(summary->ex_info.exc_cause));
    crash->vaddr = summary->ex_info.exc_vaddr;
    crash->has_vaddr = true;
}

static void fill(const esp_core_dump_summary_t *summary, aka_diag_crash_t *crash)
{
    fill_reason(summary, crash);
    fill_version(summary, crash);
    snprintf(crash->task, sizeof(crash->task), "%.*s", (int)sizeof(summary->exc_task),
             summary->exc_task);
    crash->pc = summary->exc_pc;
    crash->depth = summary->exc_bt_info.depth < AKA_DIAG_BT_MAX ? summary->exc_bt_info.depth
                                                                : AKA_DIAG_BT_MAX;
    memcpy(crash->backtrace, summary->exc_bt_info.bt, crash->depth * sizeof(uint32_t));
    crash->corrupted = summary->exc_bt_info.corrupted;
}

esp_err_t aka_diag_coredump_save(const char *dir)
{
    esp_core_dump_summary_t *summary = calloc(1, sizeof(*summary));
    aka_diag_crash_t *crash = calloc(1, sizeof(*crash));
    esp_err_t err = summary != NULL && crash != NULL ? ESP_OK : ESP_ERR_NO_MEM;
    uint32_t number = 0;
    if (err == ESP_OK) {
        err = esp_core_dump_get_summary(summary);
        if (err == ESP_OK) {
            fill(summary, crash);
        } else {
            // A dump that cannot be read still says that there was a crash.
            ESP_LOGE(TAG, "summary rc=%s", esp_err_to_name(err));
            snprintf(crash->reason, sizeof(crash->reason), "core dump unreadable");
            snprintf(crash->fw, sizeof(crash->fw), "unknown");
            crash->uptime_s = AKA_DIAG_UPTIME_UNKNOWN;
        }
        if (records.crashed.magic == AKA_DIAG_RECORD_MAGIC) {
            aka_diag_crash_apply_stall(crash, &records.crashed.stall);
        }
        number = aka_diag_crash_save(dir, crash);
        err = number != 0 ? ESP_OK : ESP_FAIL;
    }
    if (err == ESP_OK) {
        char path[64];
        aka_diag_crash_path(dir, number, path, sizeof(path));
        ESP_LOGW(TAG, "saved %s reason=%s", path, crash->reason);
        // A dump that stays is written once more after the next boot, not
        // again and again now.
        const esp_err_t erased = esp_core_dump_image_erase();
        if (erased != ESP_OK) {
            ESP_LOGE(TAG, "erase rc=%s", esp_err_to_name(erased));
        }
    }
    free(crash);
    free(summary);
    return err;
}
