// What is kept in RTC memory over a reset, so that a crash file can say how
// long the player had run. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_diag_priv.h"

aka_diag_records_t aka_diag_records_boot(aka_diag_records_t before, bool have_dump,
                                         bool after_crash, const aka_diag_record_t *now)
{
    aka_diag_records_t next = {.current = *now};
    if (!have_dump) {
        return next;
    }
    // A dump written by the run that just ended belongs to its record. Otherwise
    // it has waited for a card since an earlier run, and so has its record.
    const aka_diag_record_t *from = after_crash && before.current.magic == AKA_DIAG_RECORD_MAGIC
                                        ? &before.current
                                        : &before.crashed;
    if (from->magic == AKA_DIAG_RECORD_MAGIC) {
        next.crashed = *from;
    }
    return next;
}

void aka_diag_crash_apply_stall(aka_diag_crash_t *crash, const aka_diag_stall_t *stall)
{
    // The record comes from RTC memory: nothing in it is taken on trust.
    const int length = (int)strnlen(stall->task, sizeof(stall->task));
    if (length == 0) {
        return;
    }
    snprintf(crash->task, sizeof(crash->task), "%.*s", length, stall->task);
    snprintf(crash->reason, sizeof(crash->reason), "wdt: task=%s", crash->task);
    crash->has_vaddr = false;
    if (stall->in_dump) {
        return;
    }
    crash->depth = stall->depth < AKA_DIAG_BT_MAX ? stall->depth : AKA_DIAG_BT_MAX;
    memcpy(crash->backtrace, stall->backtrace, crash->depth * sizeof(uint32_t));
    crash->pc = crash->depth > 0 ? crash->backtrace[0] : 0;
    crash->corrupted = false;
}
