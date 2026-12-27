// The engine's output while the sound card is on: the engine's I2S output with a
// buffer of about 15 ms instead of 80 (NFR-1), and the host's mute.
#pragma once

#include <stdbool.h>

#include "aka_audio.h"

const aka_audio_sink_t *aka_uac_sink(void);
// Silent and not muted, as at boot: nothing of the last session is left.
void aka_uac_sink_reset(void);
// The host's mute, now and at every later open. May come from any task.
void aka_uac_sink_mute(bool muted);
// The DAC's volume while this sink is in use, now and at every later open.
void aka_uac_sink_volume(float db);
