// The volume curve: straight lines in dB, steeper at the quiet end. Plain C,
// tested on the host.
#include "aka_dsp.h"

#define SILENT_DB (-80.0f) // at volume 0
#define KNEE_VOLUME AKA_DSP_VOLUME_DEFAULT
#define KNEE_DB (-30.0f)
#define FULL_DB 0.0f // at volume 100

float aka_dsp_volume_db(int volume)
{
    if (volume <= 0) {
        return SILENT_DB;
    }
    if (volume >= AKA_DSP_VOLUME_MAX) {
        return FULL_DB;
    }
    if (volume <= KNEE_VOLUME) {
        return SILENT_DB + (KNEE_DB - SILENT_DB) * (float)volume / (float)KNEE_VOLUME;
    }
    return KNEE_DB
           + (FULL_DB - KNEE_DB) * (float)(volume - KNEE_VOLUME)
                 / (float)(AKA_DSP_VOLUME_MAX - KNEE_VOLUME);
}
