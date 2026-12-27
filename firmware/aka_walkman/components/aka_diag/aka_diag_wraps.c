// Two calls of other components that the linker sends through here
// (CMakeLists.txt).
#include <stdatomic.h>

#include "aka_diag_priv.h"
#include "aka_events.h"
#include "aka_lcd.h"

// The self-test cannot read the display back; what the driver says about the
// frames that the UI sends is what there is to know.
static atomic_int last_flush;
static atomic_bool flushed;

esp_err_t __real_aka_lcd_flush(void);
esp_err_t __wrap_aka_lcd_flush(void);

esp_err_t __wrap_aka_lcd_flush(void)
{
    const esp_err_t err = __real_aka_lcd_flush();
    atomic_store(&last_flush, err);
    atomic_store(&flushed, true);
    return err;
}

bool aka_diag_lcd_result(esp_err_t *out)
{
    if (!atomic_load(&flushed)) {
        return false;
    }
    *out = atomic_load(&last_flush);
    return true;
}

// The screens (ticket 026) show E02 at the first DAC clock fault. Here the first
// one is recovered from and only a second one is an error (aka_diag_recover.c),
// so the screens do not get the fault event. `ui event dac_fault` still does.
void __real_aka_extra_event(aka_event_id_t id, const void *data);
void __wrap_aka_extra_event(aka_event_id_t id, const void *data);

void __wrap_aka_extra_event(aka_event_id_t id, const void *data)
{
    if (id != AKA_EVENT_AUDIO_FAULT) {
        __real_aka_extra_event(id, data);
    }
}
