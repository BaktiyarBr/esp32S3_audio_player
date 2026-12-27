// Follows what the player plays: resumes spoken files, remembers where they
// are, and keeps their chapters. Plain C, tested on the host. spk_port.c calls
// it from its own task.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SPK_SAVE_PERIOD_MS 15000

// `root` is the card's mount point and must stay valid.
void spk_engine_init(const char *root);
const char *spk_engine_root(void);
// Called in the player task for every track that starts to be heard, with the
// path of its file, "" for a stream. Does nothing but note it.
void spk_engine_told(const char *path);
// Acts on what is new; call it a few times a second.
void spk_engine_tick(uint32_t now_ms);
// Saves the position now, for power-off.
// From hold to release no track is touched: aka_settings resumes at boot, and
// only then does this component decide where a spoken file is.
void spk_engine_hold(void);
void spk_engine_release(void);
void spk_engine_save(void);
// Forgets everything (host tests).
void spk_engine_reset(void);
// The list or the chapters changed (aka_spoken_on_change()).
void spk_engine_bump(void);
