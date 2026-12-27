// The sender's volume slider against the player's volume: no sudden loud output.
#include <math.h>

#include "aka_ap_volume.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#define TICK_MS 50u

typedef struct {
    aka_ap_volume_t volume;
    int player; // the player's volume, as the control task applies the steps
    uint32_t now_ms;
} rig_t;

static rig_t rig(int player)
{
    return (rig_t){.volume = aka_ap_volume_start(player), .player = player, .now_ms = 1000};
}

// The largest single step up that was applied.
static int run(rig_t *r, uint32_t for_ms)
{
    int largest = 0;
    for (uint32_t passed = 0; passed < for_ms; passed += TICK_MS) {
        r->now_ms += TICK_MS;
        int next = -1;
        r->volume = aka_ap_volume_step(r->volume, r->player, r->now_ms, &next);
        if (next >= 0) {
            largest = next - r->player > largest ? next - r->player : largest;
            r->player = next;
        }
    }
    return largest;
}

static void request(rig_t *r, int percent)
{
    r->volume = aka_ap_volume_request(r->volume, percent, r->player, r->now_ms);
}

static void connect(rig_t *r)
{
    r->volume = aka_ap_volume_guard(r->volume, r->now_ms);
}

static void test_the_slider_maps_to_percent_and_back(void)
{
    TEST_ASSERT_EQUAL_INT(0, aka_ap_volume_percent(-144.0f));
    TEST_ASSERT_EQUAL_INT(0, aka_ap_volume_percent(-30.0f));
    TEST_ASSERT_EQUAL_INT(50, aka_ap_volume_percent(-15.0f));
    TEST_ASSERT_EQUAL_INT(100, aka_ap_volume_percent(0.0f));
    TEST_ASSERT_EQUAL_INT(100, aka_ap_volume_percent(7.0f));
    TEST_ASSERT_EQUAL_INT(0, aka_ap_volume_percent(NAN));
    TEST_ASSERT_EQUAL_FLOAT(-144.0f, aka_ap_volume_airplay_db(0));
    TEST_ASSERT_EQUAL_FLOAT(-15.0f, aka_ap_volume_airplay_db(50));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, aka_ap_volume_airplay_db(100));
    for (int percent = 1; percent <= 100; percent++) {
        TEST_ASSERT_EQUAL_INT(percent,
                              aka_ap_volume_percent(aka_ap_volume_airplay_db(percent)));
    }
}

static void test_a_sender_that_connects_cannot_turn_it_up(void)
{
    rig_t r = rig(30);
    connect(&r);
    request(&r, 100);
    run(&r, 10000);
    TEST_ASSERT_EQUAL_INT(30, r.player);
}

static void test_a_sender_that_connects_can_turn_it_down_at_once(void)
{
    rig_t r = rig(60);
    connect(&r);
    request(&r, 10);
    run(&r, TICK_MS);
    TEST_ASSERT_EQUAL_INT(10, r.player);
}

static void test_up_is_a_ramp_after_the_guard(void)
{
    rig_t r = rig(30);
    connect(&r);
    run(&r, AKA_AP_VOLUME_GUARD_MS);
    request(&r, 100);
    const int largest = run(&r, 1000);
    TEST_ASSERT_LESS_OR_EQUAL_INT(1, largest);
    TEST_ASSERT_INT_WITHIN(1, 30 + (int)AKA_AP_VOLUME_RISE_PER_S, r.player);
    run(&r, 5000);
    TEST_ASSERT_EQUAL_INT(100, r.player);
}

static void test_a_stream_of_requests_does_not_speed_the_ramp_up(void)
{
    rig_t r = rig(0);
    for (int i = 0; i < 20; i++) { // a slider being dragged, every 50 ms
        request(&r, 100);
        run(&r, TICK_MS);
    }
    TEST_ASSERT_INT_WITHIN(2, (int)AKA_AP_VOLUME_RISE_PER_S, r.player);
}

static void test_a_long_pause_is_not_one_large_step(void)
{
    rig_t r = rig(10);
    request(&r, 100);
    r.now_ms += 60000;
    TEST_ASSERT_LESS_OR_EQUAL_INT(4, run(&r, TICK_MS));
}

static void test_down_ends_a_ramp(void)
{
    rig_t r = rig(20);
    request(&r, 90);
    run(&r, 1000);
    request(&r, 15);
    run(&r, TICK_MS);
    TEST_ASSERT_EQUAL_INT(15, r.player);
    run(&r, 2000);
    TEST_ASSERT_EQUAL_INT(15, r.player);
}

static void test_a_change_on_the_player_ends_what_the_sender_asked_for(void)
{
    rig_t r = rig(20);
    request(&r, 90);
    run(&r, 500);
    r.player = 5; // a key, or the console
    run(&r, 5000);
    TEST_ASSERT_EQUAL_INT(5, r.player);
}

// The low-battery limit, or a step that could not be set: the present volume is
// lower than the one asked for, and still the sender's doing.
static void test_something_lowering_a_senders_level_does_not_make_it_the_users(void)
{
    rig_t r = rig(20);
    request(&r, 100);
    run(&r, 5000);
    r.player = 80; // the limit
    run(&r, 2000);
    TEST_ASSERT_EQUAL_INT(80, r.player); // and no more steps up
    TEST_ASSERT_EQUAL_INT(20, aka_ap_volume_leave(r.volume, r.player));
}

static void test_a_step_that_is_cut_short_ends_the_rise(void)
{
    rig_t r = rig(20);
    request(&r, 100);
    for (int i = 0; i < 100; i++) {
        r.now_ms += TICK_MS;
        int next = -1;
        r.volume = aka_ap_volume_step(r.volume, r.player, r.now_ms, &next);
        r.player = next < 0 ? r.player : next < 30 ? next : 30; // limited to 30
        r.volume = aka_ap_volume_observe(r.volume, r.player);
    }
    TEST_ASSERT_EQUAL_INT(30, r.player);
    TEST_ASSERT_EQUAL_INT(20, aka_ap_volume_leave(r.volume, r.player));
}

static void test_turning_up_on_the_player_makes_it_the_users(void)
{
    rig_t r = rig(20);
    request(&r, 50);
    run(&r, 5000);
    r.player = 60;
    run(&r, TICK_MS);
    TEST_ASSERT_EQUAL_INT(-1, aka_ap_volume_leave(r.volume, r.player));
}

static void test_a_cancelled_rise_stays_where_it_was(void)
{
    rig_t r = rig(20);
    request(&r, 100);
    run(&r, 1000);
    const int reached = r.player;
    r.volume = aka_ap_volume_cancel(r.volume);
    run(&r, 5000);
    TEST_ASSERT_EQUAL_INT(reached, r.player);
}

static void test_leaving_gives_the_users_volume_back_if_louder(void)
{
    rig_t r = rig(25);
    request(&r, 80);
    run(&r, 5000);
    TEST_ASSERT_EQUAL_INT(25, aka_ap_volume_leave(r.volume, r.player));
}

static void test_leaving_keeps_a_quieter_volume(void)
{
    rig_t r = rig(50);
    request(&r, 10);
    run(&r, TICK_MS);
    TEST_ASSERT_EQUAL_INT(-1, aka_ap_volume_leave(r.volume, r.player));
}

static void test_leaving_keeps_what_the_user_set(void)
{
    rig_t r = rig(20);
    request(&r, 80);
    run(&r, 5000);
    r.player = 70;
    r.volume = aka_ap_volume_set_by_user(r.volume, 70);
    TEST_ASSERT_EQUAL_INT(-1, aka_ap_volume_leave(r.volume, r.player));
}

static void test_the_clock_may_wrap(void)
{
    rig_t r = rig(30);
    r.now_ms = UINT32_MAX - 1000u;
    connect(&r);
    run(&r, 2000);
    request(&r, 100);
    run(&r, 500);
    TEST_ASSERT_EQUAL_INT(30, r.player);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_slider_maps_to_percent_and_back);
    RUN_TEST(test_a_sender_that_connects_cannot_turn_it_up);
    RUN_TEST(test_a_sender_that_connects_can_turn_it_down_at_once);
    RUN_TEST(test_up_is_a_ramp_after_the_guard);
    RUN_TEST(test_a_stream_of_requests_does_not_speed_the_ramp_up);
    RUN_TEST(test_a_long_pause_is_not_one_large_step);
    RUN_TEST(test_down_ends_a_ramp);
    RUN_TEST(test_a_change_on_the_player_ends_what_the_sender_asked_for);
    RUN_TEST(test_something_lowering_a_senders_level_does_not_make_it_the_users);
    RUN_TEST(test_a_step_that_is_cut_short_ends_the_rise);
    RUN_TEST(test_turning_up_on_the_player_makes_it_the_users);
    RUN_TEST(test_a_cancelled_rise_stays_where_it_was);
    RUN_TEST(test_leaving_gives_the_users_volume_back_if_louder);
    RUN_TEST(test_leaving_keeps_a_quieter_volume);
    RUN_TEST(test_leaving_keeps_what_the_user_set);
    RUN_TEST(test_the_clock_may_wrap);
    return UNITY_END();
}
