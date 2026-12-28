#include "aka_msc_writers.h"

bool aka_msc_writers_wait(bool (*writing)(void), void (*sleep_ms)(uint32_t ms), uint32_t quiet_ms,
                          uint32_t timeout_ms)
{
    uint32_t quiet = 0;
    for (uint32_t waited = 0; waited <= timeout_ms; waited += AKA_MSC_WRITERS_POLL_MS) {
        quiet = writing() ? 0 : quiet + AKA_MSC_WRITERS_POLL_MS;
        if (quiet >= quiet_ms) {
            return true;
        }
        sleep_ms(AKA_MSC_WRITERS_POLL_MS);
    }
    return false;
}
