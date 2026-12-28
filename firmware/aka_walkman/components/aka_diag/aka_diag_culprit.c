// Which task the watchdog fired for. Plain C, tested on the host. It runs in
// the watchdog interrupt.
#include "aka_diag_priv.h"

const char *aka_diag_wdt_culprit(const aka_diag_beat_t *beats, size_t count, uint32_t now_ms,
                                 uint32_t timeout_ms)
{
    const aka_diag_beat_t *found = NULL;
    uint32_t longest = 0;
    for (size_t i = 0; i < count; i++) {
        const uint32_t silent = now_ms - beats[i].beat_ms;
        if (!beats[i].watched || silent + AKA_DIAG_WDT_MARGIN_MS < timeout_ms) {
            continue;
        }
        const bool better = found == NULL || (beats[i].running && !found->running)
                            || (beats[i].running == found->running && silent >= longest);
        if (better) {
            found = &beats[i];
            longest = silent;
        }
    }
    return found != NULL ? found->name : NULL;
}
