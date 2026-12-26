// Which task the watchdog fired for. Plain C, tested on the host. It runs in
// the watchdog interrupt.
#include "aka_diag_priv.h"

const char *aka_diag_wdt_culprit(const aka_diag_beat_t *beats, size_t count, uint32_t now_ms,
                                 uint32_t timeout_ms)
{
    const char *name = NULL;
    uint32_t longest = 0;
    for (size_t i = 0; i < count; i++) {
        const uint32_t silent = now_ms - beats[i].beat_ms;
        if (beats[i].watched && silent + AKA_DIAG_WDT_MARGIN_MS >= timeout_ms &&
            silent >= longest) {
            name = beats[i].name;
            longest = silent;
        }
    }
    return name;
}
