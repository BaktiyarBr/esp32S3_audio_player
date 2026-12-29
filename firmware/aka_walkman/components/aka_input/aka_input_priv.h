// Internal pieces of aka_input. Everything but aka_input_hw.c and
// aka_input_task.c is plain C, tested on the host; it reaches the hardware only
// through the aka_input_port_* functions.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_events.h"
#include "esp_err.h"
#include "key_map.h"

#define AKA_INPUT_SAMPLE_MS 5 // MX keys and tactile button
#define AKA_INPUT_LONG_MS 700
#define AKA_INPUT_DOUBLE_MS 300 // from one press to the next
#define AKA_INPUT_REPEAT_DELAY_MS 500
#define AKA_INPUT_REPEAT_PERIOD_MS 150
#define AKA_INPUT_ACTION_COUNT (AKA_KEY_ROTATE + 1)
#define AKA_INPUT_PHYSICAL_KEYS AKA_KEY_ENC // the MX keys and the tactile button
#define AKA_INPUT_LADDERS 2
#define AKA_INPUT_PERMILLE 1000

// The names of the events in log lines and on the console (aka_input_engine.c).
extern const char *const AKA_INPUT_ACTION_NAMES[AKA_INPUT_ACTION_COUNT];

// Encoder (aka_input_encoder.c). Levels are A << 1 | B; both are high at a detent.

#define AKA_INPUT_ENC_DETENT 3u

typedef struct {
    uint8_t ab;          // the last levels
    int8_t quarters;     // transitions since the last detent, signed
    int8_t last_dir;     // of the last step, 0 before the first
    uint32_t last_step_ms;
} aka_input_encoder_t;

typedef struct {
    aka_input_encoder_t encoder;
    int16_t value; // 0: no step. Else +-1, times 2 or 4 when turned fast.
} aka_input_encoder_step_t;

aka_input_encoder_t aka_input_encoder_init(uint8_t ab);
aka_input_encoder_step_t aka_input_encoder_update(aka_input_encoder_t encoder, uint8_t ab,
                                                  uint32_t now_ms);

// Key ladders and debounce (aka_input_keys.c)

// Which keys of a ladder are down (bit 0 the first, bit 1 the second), from the
// voltage as a fraction of the supply in thousandths. Ladder 0 has SW1 and SW2,
// ladder 1 SW3 and SW4; the engine turns them into key ids.
uint8_t aka_input_ladder_decode(int permille);

typedef struct {
    uint8_t candidate; // the last sample
    uint8_t stable;    // the last value seen twice in a row
} aka_input_debounce_t;

aka_input_debounce_t aka_input_debounce(aka_input_debounce_t state, uint8_t sample);

// Key event timing (aka_input_keys.c)

typedef struct {
    bool down;
    bool long_sent;
    bool double_armed; // a press that a second one can turn into a double
    uint32_t down_ms;  // also the time of the armed press
    uint32_t repeat_ms;
} aka_input_key_t;

#define AKA_INPUT_KEY_MAX_ACTIONS 2

typedef struct {
    aka_input_key_t key;
    uint8_t count;
    aka_key_action_t actions[AKA_INPUT_KEY_MAX_ACTIONS];
} aka_input_key_step_t;

// Takes the debounced level. `repeats`: the key sends repeat events when held.
aka_input_key_step_t aka_input_key_update(aka_input_key_t key, bool down, bool repeats,
                                          uint32_t now_ms);

// The event of an encoder push that was held for `hold_ms`. Returns false for
// none, because holding that long powers the player off.
bool aka_input_push_action(uint32_t hold_ms, aka_key_action_t *action);

// Button lock (aka_input_lock.c)

typedef struct {
    bool locked;
    uint8_t muted; // keys whose press was dropped, one bit per aka_key_id_t
} aka_input_lock_t;

typedef enum {
    AKA_INPUT_DELIVER,
    AKA_INPUT_DROP,    // locked: log it and tell the UI
    AKA_INPUT_SWALLOW, // the rest of a press that was dropped before unlocking
} aka_input_verdict_t;

typedef struct {
    aka_input_lock_t lock;
    aka_input_verdict_t verdict;
    bool toggled; // this event locked or unlocked
} aka_input_lock_step_t;

// `injected`: a test event. No key is held behind it, so only the lock applies.
aka_input_lock_step_t aka_input_lock_filter(aka_input_lock_t lock, aka_event_key_t event,
                                            bool injected);

// Engine (aka_input_engine.c): turns messages and samples into posted events.
// It has one owner, the input task, so it needs no lock.

typedef enum {
    AKA_INPUT_MSG_ENCODER,    // value: the levels A << 1 | B
    AKA_INPUT_MSG_PWR_KEY_UP, // value: how long the knob was held, ms
    AKA_INPUT_MSG_INJECT,     // inject: an event for tests
    AKA_INPUT_MSG_LOG,        // value: 1 to log every event, 0 to stop
} aka_input_msg_type_t;

typedef struct {
    aka_input_msg_type_t type;
    uint32_t at_ms; // when it happened
    uint32_t value;
    aka_event_key_t inject;
} aka_input_msg_t;

typedef struct {
    aka_input_encoder_t encoder;
    aka_input_debounce_t ladder[AKA_INPUT_LADDERS];
    aka_input_debounce_t tactile;
    aka_input_key_t keys[AKA_INPUT_PHYSICAL_KEYS];
    aka_input_lock_t lock;
    uint32_t next_sample_ms;
    uint8_t ladder_failed; // one bit per ladder, so that a failure is logged once
    bool log_events;
} aka_input_t;

aka_input_t aka_input_engine_init(uint8_t encoder_ab, uint32_t now_ms);

aka_input_t aka_input_engine_message(aka_input_t input, const aka_input_msg_t *msg);

// Samples the keys if that is due.
aka_input_t aka_input_engine_tick(aka_input_t input, uint32_t now_ms);

// Time until aka_input_engine_tick() has work again.
uint32_t aka_input_engine_wait_ms(const aka_input_t *input, uint32_t now_ms);

// Hands a message to the input task (aka_input_task.c, faked by the host tests).
esp_err_t aka_input_send(const aka_input_msg_t *msg);

// Hardware (aka_input_hw.c, faked by the host tests)

void aka_input_port_post(aka_event_id_t id, const void *payload, size_t size);
// The voltage of a key ladder as thousandths of the supply.
esp_err_t aka_input_port_ladder_read(int ladder, int *permille);
bool aka_input_port_tactile_down(void);
