#include "fake_port.h"

#include <string.h>

#include "unity.h"

static fake_event_t events[FAKE_MAX_EVENTS];
static int event_count;
static int cut_count;

void fake_port_reset(void)
{
    event_count = 0;
    cut_count = 0;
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

int fake_cut_count(void)
{
    return cut_count;
}

void aka_power_port_post(aka_event_id_t id, const void *payload, size_t size)
{
    TEST_ASSERT_LESS_THAN_INT(FAKE_MAX_EVENTS, event_count);
    fake_event_t event = {.id = id};
    TEST_ASSERT_LESS_OR_EQUAL_size_t(sizeof(event.payload), size);
    memcpy(&event.payload, payload, size);
    events[event_count++] = event;
}

esp_err_t aka_power_port_cut(void)
{
    cut_count++;
    return ESP_OK;
}
