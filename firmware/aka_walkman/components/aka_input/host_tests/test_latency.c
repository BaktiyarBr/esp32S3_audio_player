// Pin change to posted event, with the engine scheduled as the input task does
// it: it sleeps as long as the engine says, one tick late at worst.
#include <stdio.h>

#include "fake_port.h"
#include "unity.h"

#define LIMIT_MS 15
#define TICK_MS 1

void setUp(void)
{
    fake_reset();
}

void tearDown(void) {}

// Runs the task loop until something is posted or the limit is well passed.
// Returns the time of the post.
static uint32_t run_task_until_post(void)
{
    const uint32_t give_up_ms = fake.now_ms + 100;
    uint32_t wake_ms = fake.now_ms;
    while (fake_event_count() == 0 && fake.now_ms < give_up_ms) {
        if (fake.now_ms >= wake_ms) {
            fake_input = aka_input_engine_tick(fake_input, fake.now_ms);
            wake_ms = fake.now_ms + aka_input_engine_wait_ms(&fake_input, fake.now_ms) + TICK_MS;
        }
        fake.now_ms++;
    }
    TEST_ASSERT_GREATER_THAN_INT(0, fake_event_count());
    return fake_event(0).at_ms;
}

// The worst case over every moment the change can fall between two samples.
static uint32_t worst_latency(void (*change_pin)(void))
{
    uint32_t worst_ms = 0;
    for (uint32_t phase = 0; phase < 2 * (AKA_INPUT_SAMPLE_MS + TICK_MS); phase++) {
        fake_reset();
        fake_run(100 + phase);
        const uint32_t changed_ms = fake.now_ms;
        change_pin();
        const uint32_t latency_ms = run_task_until_post() - changed_ms;
        worst_ms = latency_ms > worst_ms ? latency_ms : worst_ms;
    }
    return worst_ms;
}

static void press_mx1(void)
{
    fake.ladder[0] = 520;
}

static void press_mx3(void)
{
    fake.ladder[1] = 640;
}

static void press_mx4(void)
{
    fake.ladder[0] = 640;
}

static void press_tactile(void)
{
    fake.tactile_down = true;
}

static void check(const char *name, void (*change_pin)(void))
{
    const uint32_t worst_ms = worst_latency(change_pin);
    printf("latency %s worst=%u ms\n", name, (unsigned)worst_ms);
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(LIMIT_MS, worst_ms);
}

static void test_mx_keys(void)
{
    check("mx1", press_mx1);
    check("mx3", press_mx3);
    check("mx4", press_mx4);
}

static void test_tactile_button(void)
{
    check("src", press_tactile);
}

// The encoder is not sampled: the edge that completes a detent posts at once.
static void test_encoder(void)
{
    static const uint8_t detent[] = {1, 0, 2, 3};
    for (int i = 0; i < 4; i++) {
        fake_message((aka_input_msg_t){.type = AKA_INPUT_MSG_ENCODER, .value = detent[i]});
        fake.now_ms += 2;
    }
    TEST_ASSERT_EQUAL_INT(1, fake_event_count());
    TEST_ASSERT_EQUAL_UINT32(6, fake_event(0).at_ms); // when the last edge came
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mx_keys);
    RUN_TEST(test_tactile_button);
    RUN_TEST(test_encoder);
    return UNITY_END();
}
