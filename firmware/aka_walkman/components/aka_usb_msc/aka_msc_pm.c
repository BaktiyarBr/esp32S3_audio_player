// The power saving policy (aka_pm) caps the CPU at 80 MHz while nothing plays
// or scans. A copy is work too: while the computer has the card it counts as
// busy (CMakeLists.txt wraps the call). Sleep and auto-off need no help: the
// policy holds both off in every mode but "local".
#include "aka_msc_session.h"
#include "aka_pm_priv.h"

int __real_aka_pm_max_mhz(aka_pm_load_t load);
int __wrap_aka_pm_max_mhz(aka_pm_load_t load);

int __wrap_aka_pm_max_mhz(aka_pm_load_t load)
{
    load.busy = load.busy || aka_msc_session_owns_card();
    return __real_aka_pm_max_mhz(load);
}
