// A profile on the sound: its bands go into aka_dsp's equaliser and its preamp
// is applied here, ahead of the equaliser. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_hp_profile.h"

#define AKA_HP_PREAMP_TENTHS_MIN (-240)
#define AKA_HP_PREAMP_TENTHS_MAX 120

// The preamp stage. set() may come from any task, apply() runs in the audio
// feed task: it does not block or log.
void aka_hp_preamp_set(float db);
float aka_hp_preamp_db(void);
void aka_hp_preamp_apply(int32_t *frames, size_t n);

// DSD passes the preamp stage by, so the DAC's DSD volume takes the preamp
// (aka_hp_dsd.c). Call after every change of the preamp; not from the feed task.
void aka_hp_dsd_follow_preamp(void);
// Logs the next time the DAC is unmuted, with its gain and volume.
void aka_hp_dsd_report_unmute(void);

// The following are called from one task only.

// The preamp of the profile that was in force before the restart.
void aka_hp_sound_restore(void);
// Puts the profile in force. The user's own equaliser is kept for _off().
// No step on the way is louder than the sound before or after. A preamp above
// 0 dB is not applied. The preamp stays until _off() or another profile: the
// equaliser may be changed meanwhile, and taking it away then could make the
// sound louder.
void aka_hp_sound_use(const aka_hp_profile_t *profile);
// Whether going to `next` (NULL: off) takes preamp attenuation away.
bool aka_hp_sound_louder(const aka_hp_profile_t *next);
// Back to the user's own equaliser. Does nothing without a profile.
void aka_hp_sound_off(void);
// The name of the profile in force, "" for none.
void aka_hp_sound_name(char *out, size_t size);
