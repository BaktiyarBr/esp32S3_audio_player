// The speed stage in the player's one transform: aka_dsp's ReplayGain first,
// then the time stretcher.
//
// TEMPORARY (ticket 048): the player has a single transform and aka_dsp uses
// it, so this component calls aka_dsp's private aka_dsp_transform() and reads
// the format of the stream from aka_dsp_shared_read(). Follow-up: a chain of
// transforms in aka_player, which would make both uses go away.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// The speed to stretch to. Takes effect with the next block; 1.0 is bit exact.
void spk_chain_set_speed(float speed);
float spk_chain_speed(void);

// Puts the speed stage into the player in place of aka_dsp's transform, or
// aka_dsp's back. What the stretcher held is dropped. Not from the player task.
// `root`: the card's mount point. ESP_ERR_NO_MEM without buffers.
esp_err_t spk_chain_install(const char *root);
esp_err_t spk_chain_remove(void);
bool spk_chain_installed(void);
// Drops what the stretcher holds, before a seek.
void spk_chain_reset(void);

// The player has been reset under it (host tests).
void spk_chain_forget(void);

// Whether files of the stream that is open can be stretched (up to 48 kHz).
bool spk_chain_rate_ok(void);
// Share of one core the stretcher takes, per audio second; 0 if it is idle.
unsigned spk_chain_cpu_pct(void);
