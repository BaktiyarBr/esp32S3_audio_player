// Who listens to the sound: the visualizer while it is seen, and the screen
// that asked for the band levels. The audio is tapped while one of them does.
// UI task only. Plain C, tested on the host.
#include <stdatomic.h>

#include "aka_bands.h"
#include "aka_extra_priv.h"

_Static_assert(AKA_BANDS_COUNT == AKA_EXTRA_BANDS, "the analysis' bands");

// Written by the UI task, read by the task that analyses.
static atomic_bool for_meter;
static atomic_bool for_bands;

void aka_extra_bands_reset(void)
{
    atomic_store(&for_meter, false);
    atomic_store(&for_bands, false);
}

bool aka_extra_listening(void)
{
    return atomic_load(&for_meter) || atomic_load(&for_bands);
}

static void listen_as(atomic_bool *who, bool on)
{
    const bool before = aka_extra_listening();
    atomic_store(who, on);
    if (aka_extra_listening() != before) {
        aka_extra_port_meter(!before);
        aka_extra_port_wake();
    }
}

void aka_extra_meter_seen(bool seen)
{
    listen_as(&for_meter, seen);
}

void aka_bands_listen(bool on)
{
    listen_as(&for_bands, on);
}

void aka_bands_levels(uint8_t levels[AKA_BANDS_COUNT])
{
    const aka_extra_levels_t now = aka_extra_port_levels();
    for (int band = 0; band < AKA_BANDS_COUNT; band++) {
        levels[band] = atomic_load(&for_bands)
                           ? (uint8_t)(now.bars[band] * AKA_BANDS_FULL / AKA_EXTRA_SPECTRUM_PIXELS)
                           : 0;
    }
}
