// Host version of the engine's port layer. There is no feed task: waiting for
// it, and fake_step(), run one step of it on the test's thread. The fake I2S
// records every frame it is given.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_audio_port.h"
#include "aka_audio_priv.h"

#define FAKE_RING_BYTES (512 * 1024) // 65536 frames

// Closes the stream, restores the sink and forgets everything recorded.
void fake_reset(void);

// Up to `steps` turns of the feed task; stops early when it has nothing to do.
void fake_step(int steps);
// Steps until the ring buffer is empty.
void fake_play_out(void);

// Frames the fake I2S has taken since the last reset, silence included.
size_t fake_frames(void);
const int32_t *fake_capture(void);

// The DAC and I2S calls so far, e.g. "mute=1 format=48000/16 i2s_open ...".
const char *fake_calls(void);
void fake_forget_calls(void);

// The DAC clock stops: I2S takes nothing and each write times out.
void fake_set_clock(bool running);
// The next dac_restart calls return this.
void fake_fail_restart(esp_err_t err);
// The next dac_format calls return this.
void fake_fail_format(esp_err_t err);
// The next dac_dop calls that would change the mode return this.
void fake_fail_dop(esp_err_t err);
// Whether the fake DAC decodes DoP. A dac_restart leaves it in PCM, as one of a
// DAC that was off does.
bool fake_dac_dop(void);
// fake_frames() at the last unmute.
size_t fake_frames_at_unmute(void);
void fake_set_underflows(uint32_t count);

bool fake_pm_locked(void);
int fake_fault_count(void);
aka_event_audio_fault_t fake_last_fault(void);
void fake_advance_ms(uint32_t ms);

// The feed task has the higher priority: with this it runs as soon as it is
// woken, before the caller goes on (up to `steps` turns). 0 switches it off.
void fake_set_preempting(int steps);
// Runs the monitor task while a control call waits for the feed task.
void fake_set_monitoring(bool monitoring);
// Another task, run once while a control call waits for the feed task.
void fake_on_wait(void (*fn)(void));
