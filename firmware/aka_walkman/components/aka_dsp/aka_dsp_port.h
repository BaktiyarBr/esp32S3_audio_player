// What aka_dsp needs from the system: aka_dsp_port_idf.c on the board, a fake in
// the host tests.
#pragma once

#include <stdint.h>

// The settings. May block for a while (I2C); never taken by the hooks.
void aka_dsp_port_lock(void);
void aka_dsp_port_unlock(void);
// The copy the hooks read. Held for a few instructions only.
void aka_dsp_port_shared_lock(void);
void aka_dsp_port_shared_unlock(void);

int64_t aka_dsp_port_now_us(void);
