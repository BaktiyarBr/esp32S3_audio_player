// Fake hardware of aka_input for the host tests: the clock, the ladder voltages,
// the tactile button, and a record of the posted events. It also drives the
// engine the way the input task does.
#pragma once

#include "aka_input_priv.h"

#define FAKE_MAX_EVENTS 128
#define FAKE_RELEASED 1000 // permille of an idle ladder

typedef struct {
    aka_event_id_t id;
    uint32_t at_ms;
    union {
        aka_event_key_t key;
        aka_event_lock_t lock;
    } payload;
} fake_event_t;

typedef struct {
    uint32_t now_ms;
    int ladder[AKA_INPUT_LADDERS]; // permille
    esp_err_t ladder_result;
    bool tactile_down;
    int sent_count; // messages handed to aka_input_send()
    aka_input_msg_t sent;
} fake_port_t;

extern fake_port_t fake;
extern aka_input_t fake_input;

// A new engine, idle hardware and an empty record.
void fake_reset(void);
// Lets the clock run, sampling whenever the engine asks for it.
void fake_run(uint32_t duration_ms);
void fake_message(aka_input_msg_t msg);
void fake_inject(aka_key_id_t key, aka_key_action_t action, int16_t value);
void fake_clear_events(void);
int fake_event_count(void);
fake_event_t fake_event(int index);
// Checks that event `index` is a key event with this id, key and action.
void fake_expect_key(int index, aka_event_id_t id, aka_key_id_t key, aka_key_action_t action);
