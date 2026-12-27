// What aka_dsd needs from the system besides the audio engine and the DAC
// driver. The host tests replace this layer.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Whether a stream is open in the audio engine.
bool aka_dsd_port_audio_busy(void);
// Whether the DAC is muted.
bool aka_dsd_port_dac_muted(void);
// Waits at least `ms`.
void aka_dsd_port_delay_ms(uint32_t ms);
