// What is kept in RTC memory over a reset, so that a crash file can say how
// long the player had run. Plain C, tested on the host.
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
