// Fake audio engine and player port for the host tests.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_audio.h"
#include "aka_events.h"
#include "aka_player_port.h"

#define FAKE_CAPTURE_FRAMES 65536
#define FAKE_EVENTS_MAX 64

typedef struct {
    int rate;
    int bits;
    uint32_t flags;
    bool open;
    bool paused;
    size_t capacity;      // of the ring buffer, frames
    size_t buffered;      // frames waiting to be heard
    uint64_t frames_out;  // frames heard
    uint64_t written;     // frames taken by write() since the reset
    uint32_t underruns;
    bool start_fails;     // the output does not start: write() keeps the frames
    uint32_t stop_ms;     // what stopping the output costs beyond the frames
    int opens;
    int closes;
    int flushes;
    int32_t capture[FAKE_CAPTURE_FRAMES * 2]; // the first frames written
} fake_audio_t;

typedef struct {
    aka_event_id_t id;
    int32_t queue_index;
    char source[AKA_EVENT_NAME_LEN];
} fake_event_t;

// The CS43131 as aka_dsd drives it. The engine's sink mutes it when the output
// stops and unmutes it when it starts, and so does the fake engine.
typedef struct {
    bool muted;
    bool dop;
    bool running;      // the output
    int dop_on_fails;  // the next calls of set_dop(true) that fail
    int dop_off_fails; // and of set_dop(false); the DAC stays in DoP then
    bool unmute_fails;
    bool silent_output; // one that does not unmute, as at resume
    // What must never happen, counted:
    int wrong_mode;     // frames written that are not what the DAC decodes
    int broken_markers; // DoP frames that do not go on alternating
    int stopped_loud;   // a DoP output stopped while not muted
    int switched_loud;  // DoP switched while not muted or with the output running
    // The calls and writes so far, e.g. "open176400bp mute format176400 dop-on".
    char trace[4096];
} fake_dac_t;

extern fake_dac_t fake_dac;
extern fake_audio_t fake_audio;
extern fake_event_t fake_events[FAKE_EVENTS_MAX];
extern size_t fake_event_count;

// Stops the player, empties queue, sessions, log and the fakes.
void fake_reset(void);
// Lets the player work and the output play until the player has nothing to do
// or `max_ms` have passed. Returns the milliseconds that passed.
uint32_t fake_run(uint32_t max_ms);
size_t fake_events_of(aka_event_id_t id);
// A WAV file of `frames` frames whose 16-bit samples are the frame number
// (the right channel negated). Returns its path.
const char *fake_wav(const char *name, int channels, uint32_t rate, uint32_t frames);
