// The formats. USB full speed carries 1023 bytes per millisecond in one
// isochronous packet, so 24 bit ends at 96 kHz (docs/usb-feasibility.md).
#include "aka_uac_priv.h"

#define MS_PER_S 1000u

static const uint32_t RATES[] = {44100, 48000, 88200, 96000, 176400, 192000};

#define ALL_RATES (sizeof(RATES) / sizeof(RATES[0]))
#define NARROW_RATES 4 // up to 96000

static const aka_uac_formats_t HIRES = {
    .rates = RATES,
    .rate_count = ALL_RATES,
    .alt = {{.bits = 16, .subslot = 2, .max_rate = 192000},
            {.bits = 24, .subslot = 3, .max_rate = 96000}},
};

static const aka_uac_formats_t NARROW = {
    .rates = RATES,
    .rate_count = NARROW_RATES,
    .alt = {{.bits = 16, .subslot = 2, .max_rate = 96000},
            {.bits = 24, .subslot = 3, .max_rate = 48000}},
};

const aka_uac_formats_t *aka_uac_formats(bool hires)
{
    return hires ? &HIRES : &NARROW;
}

uint16_t aka_uac_packet_bytes(const aka_uac_alt_t *alt)
{
    return (uint16_t)((alt->max_rate / MS_PER_S + 1) * AKA_UAC_CHANNELS * alt->subslot);
}

bool aka_uac_rate_ok(const aka_uac_formats_t *formats, uint16_t alt, uint32_t rate)
{
    if (alt > AKA_UAC_ALTS || (alt > 0 && rate > formats->alt[alt - 1].max_rate)) {
        return false;
    }
    for (size_t i = 0; i < formats->rate_count; i++) {
        if (formats->rates[i] == rate) {
            return true;
        }
    }
    return false;
}
