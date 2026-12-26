#include "fake_port.h"

#include <string.h>

#include "unity.h"

fake_port_t fake;
aka_input_t fake_input;

static fake_event_t events[FAKE_MAX_EVENTS];
static int event_count;

void fake_reset(void)
{
    fake = (fake_port_t){.ladder = {FAKE_RELEASED, FAKE_RELEASED}};
    fake_input = aka_input_engine_init(AKA_INPUT_ENC_DETENT, fake.now_ms);
    fake_clear_events();
}

void fake_run(uint32_t duration_ms)
{
    const uint32_t end_ms = fake.now_ms + duration_ms;
    while (fake.now_ms != end_ms) {
        fake_input = aka_input_engine_tick(fake_input, fake.now_ms);
        fake.now_ms++;
    }
}

void fake_message(aka_input_msg_t msg)
{
    msg.at_ms = fake.now_ms;
    fake_input = aka_input_engine_message(fake_input, &msg);
}

void fake_inject(aka_key_id_t key, aka_key_action_t action, int16_t value)
{
    fake_message((aka_input_msg_t){
        .type = AKA_INPUT_MSG_INJECT,
        .inject = {.key = key, .action = action, .value = value},
    });
}

void fake_clear_events(void)
{
    event_count = 0;
}

int fake_event_count(void)
{
    return event_count;
}

fake_event_t fake_event(int index)
{
    TEST_ASSERT_LESS_THAN_INT(event_count, index);
    return events[index];
}

void fake_expect_key(int index, aka_event_id_t id, aka_key_id_t key, aka_key_action_t action)
{
    const fake_event_t event = fake_event(index);
    TEST_ASSERT_EQUAL_INT(id, event.id);
    TEST_ASSERT_EQUAL_INT(key, event.payload.key.key);
    TEST_ASSERT_EQUAL_INT(action, event.payload.key.action);
}

void aka_input_port_post(aka_event_id_t id, const void *payload, size_t size)
{
    TEST_ASSERT_LESS_THAN_INT(FAKE_MAX_EVENTS, event_count);
    fake_event_t event = {.id = id, .at_ms = fake.now_ms};
    TEST_ASSERT_LESS_OR_EQUAL_size_t(sizeof(event.payload), size);
    memcpy(&event.payload, payload, size);
    events[event_count++] = event;
}

esp_err_t aka_input_port_ladder_read(int ladder, int *permille)
{
    if (fake.ladder_result == ESP_OK) {
        *permille = fake.ladder[ladder];
    }
    return fake.ladder_result;
}

bool aka_input_port_tactile_down(void)
{
    return fake.tactile_down;
}

esp_err_t aka_input_send(const aka_input_msg_t *msg)
{
    fake.sent = *msg;
    fake.sent_count++;
    return ESP_OK;
}
