// Plug state, measurement and gain: the rules that keep the headphones at a safe
// level. Plain C, tested on the host; everything it does to the board goes
// through aka_hp_port.h. Every function is called from the headphones task only.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_cs43131.h"

#define AKA_HP_POLL_MS 250
#define AKA_HP_STABLE_MS 1000   // present without a break before a measurement
#define AKA_HP_UNKNOWN_MS 750   // neither plugged nor unplugged for this long: out
#define AKA_HP_PLUG_MS 4000     // at a wake: to say which of the two, and to stay
#define AKA_HP_WAKE_STEP_MS 20

typedef enum {
    AKA_HP_OUT,      // nothing plugged in
    AKA_HP_SETTLING, // a plug is in, waiting for it to stay
    AKA_HP_IN,       // measured (or the measurement failed)
} aka_hp_state_t;

typedef struct {
    aka_hp_state_t state;
    bool present;       // of the last poll that said either way
    bool measured;      // `ohm` holds a good measurement of what is plugged in
    float ohm;          // of it, else 0
    aka_cs43131_gain_t auto_gain; // what Auto picked for it
    aka_cs43131_gain_t given; // to it: the gain its volume was last set for
    bool dac_was_off;   // the DAC lost power since the last poll
    unsigned power_ups; // of the DAC, as far as they are dealt with
    bool recheck;       // the same plug is measured again after that
    bool unchecked;     // a wake went on without a look: measure at the next one
    bool unproven;      // not watched all along: no standby until measured again
    bool owes_resume;   // we paused the playback and have to start it again
    bool toast_owed;    // `No headphones` was not yet shown for this playback
    uint32_t since_ms;  // start of the unbroken presence
    uint32_t unknown_ms; // start of the reading that says neither
    bool unknown;
} aka_hp_logic_t;

aka_hp_logic_t aka_hp_logic_start(void);
// Every AKA_HP_POLL_MS, and once after each DAC power-up.
void aka_hp_logic_poll(aka_hp_logic_t *hp, uint32_t now_ms);
// The DAC was powered down while idle and is coming back, before anything is
// heard. `same_plug`: the DAC has watched the jack all along and saw nothing
// come out. Never pauses or resumes.
void aka_hp_logic_wake(aka_hp_logic_t *hp, bool same_plug, uint32_t now_ms);
// A wake went on without aka_hp_logic_wake(): nothing is measured over sound.
void aka_hp_logic_wake_missed(aka_hp_logic_t *hp, uint32_t now_ms);
// Takes note of such a wake, before anything else acts on the state from before
// it. true: there was one.
bool aka_hp_logic_catch_up(aka_hp_logic_t *hp, uint32_t now_ms);
// Nobody looked at the jack for longer than a poll or so. Headphones swapped
// meanwhile would look unchanged, so a standby must not vouch for this plug.
void aka_hp_logic_stalled(aka_hp_logic_t *hp);
// `hp measure`: measures again now. false: nothing plugged in, or not settled.
bool aka_hp_logic_measure(aka_hp_logic_t *hp, uint32_t now_ms);
// The `gain` or `gain_auto` setting has changed.
void aka_hp_logic_settings_changed(aka_hp_logic_t *hp);
// The manual gain to leave behind when Auto is switched off: the one it picked,
// `low` with nothing measured.
aka_cs43131_gain_t aka_hp_logic_auto_off_gain(const aka_hp_logic_t *hp);
// What the `gain` setting and its menu row show under Auto, with the DAC at
// `on_dac`: the lower of that and the gain picked, so that a gain the user has
// just set is never taken for Auto's.
aka_cs43131_gain_t aka_hp_logic_shown_gain(const aka_hp_logic_t *hp, aka_cs43131_gain_t on_dac);
// The user has put a profile in force (`has_gain`: it names one that counts for
// this load) or taken it out. Does nothing without Auto and a good measurement.
void aka_hp_logic_profile_gain(aka_hp_logic_t *hp, bool has_gain, aka_cs43131_gain_t gain);
