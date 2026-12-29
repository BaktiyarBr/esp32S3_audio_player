// Turns encoder levels, key samples, power-key and test messages into posted
// events and log lines. Plain C, tested on the host.
#include "aka_input_priv.h"
#include "esp_log.h"

#define KEYS_PER_LADDER 2
#define TACTILE_DOWN 1u

static const char *TAG = "input";

// The key id of each switch, by ladder and by bit of aka_input_ladder_decode().
// The ids stand for functions, so they follow the places of the keys, not the
// switch numbers.
static const aka_key_id_t LADDER_KEYS[AKA_INPUT_LADDERS][KEYS_PER_LADDER] = {
    {AKA_KEY_MX1, AKA_KEY_MX4}, // SW1 bottom left, SW2 bottom right
    {AKA_KEY_MX2, AKA_KEY_MX3}, // SW3 top left, SW4 top right
};

const char *const AKA_INPUT_ACTION_NAMES[AKA_INPUT_ACTION_COUNT] = {
    [AKA_KEY_PRESS] = "press", [AKA_KEY_RELEASE] = "release", [AKA_KEY_PUSH] = "push",
    [AKA_KEY_LONG] = "long",   [AKA_KEY_DOUBLE] = "double",   [AKA_KEY_REPEAT] = "repeat",
    [AKA_KEY_ROTATE] = "rot",
};

static void post_key(aka_event_id_t id, aka_event_key_t event)
{
    aka_input_port_post(id, &event, sizeof(event));
}

// The one way out for every event, real or injected: through the lock.
static aka_input_t dispatch(aka_input_t input, aka_event_key_t event, bool injected)
{
    const aka_input_lock_step_t step = aka_input_lock_filter(input.lock, event, injected);
    const char *key = AKA_KEY_MAP[event.key].name;
    const char *action = AKA_INPUT_ACTION_NAMES[event.action];
    input.lock = step.lock;

    if (step.verdict == AKA_INPUT_DROP) {
        ESP_LOGI(TAG, "dropped key=%s evt=%s", key, action);
        post_key(AKA_EVENT_LOCKED_KEY, event);
    }
    if (step.verdict != AKA_INPUT_DELIVER) {
        return input;
    }
    if (input.log_events) {
        ESP_LOGI(TAG, "key=%s evt=%s val=%d", key, action, (int)event.value);
    }
    post_key(AKA_EVENT_KEY, event);
    if (step.toggled) {
        const aka_event_lock_t payload = {.locked = step.lock.locked};
        ESP_LOGI(TAG, "lock=%d", (int)payload.locked);
        aka_input_port_post(AKA_EVENT_LOCK_CHANGED, &payload, sizeof(payload));
    }
    return input;
}

aka_input_t aka_input_engine_init(uint8_t encoder_ab, uint32_t now_ms)
{
    return (aka_input_t){
        .encoder = aka_input_encoder_init(encoder_ab),
        .next_sample_ms = now_ms,
    };
}

static aka_input_t encoder_levels(aka_input_t input, uint8_t ab, uint32_t at_ms)
{
    const aka_input_encoder_step_t step = aka_input_encoder_update(input.encoder, ab, at_ms);
    input.encoder = step.encoder;
    if (step.value == 0) {
        return input;
    }
    return dispatch(
        input, (aka_event_key_t){.key = AKA_KEY_ENC, .action = AKA_KEY_ROTATE, .value = step.value},
        false);
}

static aka_input_t push_released(aka_input_t input, uint32_t hold_ms)
{
    aka_key_action_t action;
    if (!aka_input_push_action(hold_ms, &action)) {
        return input;
    }
    return dispatch(input, (aka_event_key_t){.key = AKA_KEY_ENC, .action = action}, false);
}

aka_input_t aka_input_engine_message(aka_input_t input, const aka_input_msg_t *msg)
{
    switch (msg->type) {
    case AKA_INPUT_MSG_ENCODER: return encoder_levels(input, (uint8_t)msg->value, msg->at_ms);
    case AKA_INPUT_MSG_PWR_KEY_UP: return push_released(input, msg->value);
    case AKA_INPUT_MSG_INJECT: return dispatch(input, msg->inject, true);
    case AKA_INPUT_MSG_LOG: input.log_events = msg->value != 0; return input;
    }
    return input;
}

// A failed read leaves the ladder's keys as they were.
static aka_input_t sample_ladder(aka_input_t input, int ladder)
{
    const uint8_t bit = (uint8_t)(1u << ladder);
    int permille = 0;
    const esp_err_t err = aka_input_port_ladder_read(ladder, &permille);
    if (err != ESP_OK) {
        if (!(input.ladder_failed & bit)) {
            ESP_LOGE(TAG, "ladder %d read rc=%s", ladder, esp_err_to_name(err));
        }
        input.ladder_failed |= bit;
        return input;
    }
    input.ladder_failed &= (uint8_t)~bit;
    input.ladder[ladder] = aka_input_debounce(input.ladder[ladder],
                                              aka_input_ladder_decode(permille));
    return input;
}

// The debounced keys that are down, one bit per aka_key_id_t.
static unsigned keys_down(const aka_input_t *input)
{
    unsigned down = 0;
    for (int ladder = 0; ladder < AKA_INPUT_LADDERS; ladder++) {
        for (int bit = 0; bit < KEYS_PER_LADDER; bit++) {
            const unsigned pressed = (input->ladder[ladder].stable >> bit) & 1u;
            down |= pressed << LADDER_KEYS[ladder][bit];
        }
    }
    return down | ((unsigned)input->tactile.stable << AKA_KEY_SRC);
}

static aka_input_t update_key(aka_input_t input, aka_key_id_t key, bool down, uint32_t now_ms)
{
    const aka_input_key_step_t step = aka_input_key_update(input.keys[key], down,
                                                           AKA_KEY_MAP[key].scroll_repeat, now_ms);
    input.keys[key] = step.key;
    for (int i = 0; i < step.count; i++) {
        input = dispatch(input, (aka_event_key_t){.key = key, .action = step.actions[i]}, false);
    }
    return input;
}

aka_input_t aka_input_engine_tick(aka_input_t input, uint32_t now_ms)
{
    if ((int32_t)(now_ms - input.next_sample_ms) < 0) {
        return input;
    }
    input.next_sample_ms += AKA_INPUT_SAMPLE_MS;
    // After a stall, carry on from now instead of catching up in a burst.
    if ((int32_t)(now_ms - input.next_sample_ms) >= 0) {
        input.next_sample_ms = now_ms + AKA_INPUT_SAMPLE_MS;
    }

    for (int ladder = 0; ladder < AKA_INPUT_LADDERS; ladder++) {
        input = sample_ladder(input, ladder);
    }
    input.tactile = aka_input_debounce(input.tactile,
                                       aka_input_port_tactile_down() ? TACTILE_DOWN : 0);

    const unsigned down = keys_down(&input);
    for (int key = 0; key < AKA_INPUT_PHYSICAL_KEYS; key++) {
        input = update_key(input, (aka_key_id_t)key, (down >> key) & 1u, now_ms);
    }
    return input;
}

uint32_t aka_input_engine_wait_ms(const aka_input_t *input, uint32_t now_ms)
{
    const int32_t left = (int32_t)(input->next_sample_ms - now_ms);
    return left > 0 ? (uint32_t)left : 0;
}
