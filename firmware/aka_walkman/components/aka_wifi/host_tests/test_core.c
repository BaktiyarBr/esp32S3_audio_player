// Who gets Wi-Fi and when (E-9), and how networks are joined, on a fake radio.
#include <string.h>

#include "fake_wifi.h"
#include "host_log.h"
#include "unity.h"

static bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

void setUp(void)
{
    aka_host_log_reset();
    fake_reset();
}

void tearDown(void) {}

// The console's echo is test_store's.
void __real_aka_console_out_input(const char *typed, const char *added)
{
    (void)typed;
    (void)added;
}

static void save(const char *ssid)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_add(ssid, "password1"));
}

static aka_wifi_status_t status(void)
{
    return aka_wifi_core_status();
}

static void connect_to(const char *ssid)
{
    save(ssid);
    fake_in_reach(ssid, NULL);
    fake_send(AKA_WIFI_MSG_CONNECT);
    fake_scanned();
    fake_joined();
    TEST_ASSERT_EQUAL(AKA_WIFI_UP, status().state);
}

static void choose(const char *ssid, const char *pass)
{
    aka_wifi_msg_t msg = {.type = AKA_WIFI_MSG_CHOSEN};
    strcpy(msg.text, ssid);
    strcpy(msg.pass, pass);
    aka_wifi_core_handle(&msg, fake_now);
}

static void test_no_light_sleep_from_before_the_start_until_wifi_is_off(void)
{
    TEST_ASSERT_FALSE(fake.awake);
    fake_reason(AKA_WIFI_MSG_ACQUIRE, "web");
    TEST_ASSERT_TRUE(fake.awake_at_start);
    TEST_ASSERT_TRUE(fake.awake);
    fake_reason(AKA_WIFI_MSG_RELEASE, "web");
    TEST_ASSERT_FALSE(fake.awake);
}

static void test_no_light_sleep_while_a_failed_start_waits_to_be_retried(void)
{
    fake.radio_result = ESP_ERR_NO_MEM;
    fake_reason(AKA_WIFI_MSG_ACQUIRE, "web");
    TEST_ASSERT_TRUE(fake.awake);
    fake_send(AKA_WIFI_MSG_OFF);
    TEST_ASSERT_FALSE(fake.awake);
}

static void test_two_holds_start_the_radio_once_and_the_last_release_stops_it(void)
{
    save("home");
    fake_reason(AKA_WIFI_MSG_ACQUIRE, "scrobble");
    fake_reason(AKA_WIFI_MSG_ACQUIRE, "time");
    TEST_ASSERT_EQUAL_INT(1, fake.radio_on);
    TEST_ASSERT_TRUE(fake.wanted);
    fake_reason(AKA_WIFI_MSG_RELEASE, "scrobble");
    TEST_ASSERT_EQUAL_INT(0, fake.radio_off);
    fake_reason(AKA_WIFI_MSG_RELEASE, "time");
    TEST_ASSERT_EQUAL_INT(1, fake.radio_off);
    TEST_ASSERT_EQUAL_INT(1, fake.radio_on);
    TEST_ASSERT_EQUAL(AKA_WIFI_OFF, status().state);
    TEST_ASSERT_FALSE(fake.wanted);
}

static void test_the_same_reason_holds_twice_and_a_stranger_releases_nothing(void)
{
    fake_reason(AKA_WIFI_MSG_ACQUIRE, "radio");
    fake_reason(AKA_WIFI_MSG_ACQUIRE, "radio");
    fake_reason(AKA_WIFI_MSG_RELEASE, "nobody");
    fake_reason(AKA_WIFI_MSG_RELEASE, "radio");
    TEST_ASSERT_TRUE(fake.radio);
    fake_reason(AKA_WIFI_MSG_RELEASE, "radio");
    TEST_ASSERT_FALSE(fake.radio);
}

static void test_wifi_connect_lasts_until_the_mode_changes(void)
{
    connect_to("home");
    fake_mode(true);
    TEST_ASSERT_FALSE(fake.radio);
    TEST_ASSERT_EQUAL_INT(1, fake.went_down);
    TEST_ASSERT_FALSE(fake.services);
}

static void test_wifi_off_ends_holds_until_one_is_taken_again(void)
{
    save("home");
    fake_reason(AKA_WIFI_MSG_ACQUIRE, "radio");
    fake_send(AKA_WIFI_MSG_OFF);
    TEST_ASSERT_FALSE(fake.radio);
    fake_reason(AKA_WIFI_MSG_ACQUIRE, "time");
    TEST_ASSERT_TRUE(fake.radio);
}

static void test_joins_the_most_recently_used_network_that_is_there(void)
{
    save("third");
    save("second");
    save("first");
    fake_in_reach("third", "second");
    fake_send(AKA_WIFI_MSG_CONNECT);
    TEST_ASSERT_TRUE(logged("connecting"));
    TEST_ASSERT_EQUAL_INT(1, fake.scans);
    fake_scanned();
    TEST_ASSERT_EQUAL_STRING("second", fake.ssid);
    fake_joined();
    TEST_ASSERT_EQUAL_STRING("second", status().ssid);
    TEST_ASSERT_TRUE(fake.services);
    TEST_ASSERT_TRUE(fake.power_save);
    TEST_ASSERT_EQUAL_INT(1, fake.went_up);
    TEST_ASSERT_TRUE(logged("state=up ssid=second ip=192.168.1.42 rssi=-50"));
    aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX];
    TEST_ASSERT_EQUAL_INT(3, aka_wifi_store_list(out));
    TEST_ASSERT_EQUAL_STRING("second", out[0].ssid);
}

static void test_a_refused_password_is_reported_and_the_next_network_tried(void)
{
    save("other");
    save("home");
    fake_in_reach("home", "other");
    fake_send(AKA_WIFI_MSG_CONNECT);
    fake_scanned();
    fake_refused();
    TEST_ASSERT_TRUE(logged("auth failed"));
    TEST_ASSERT_EQUAL_STRING("other", fake.ssid);
    fake_refused();
    TEST_ASSERT_EQUAL(AKA_WIFI_FAIL_AUTH, status().failure);
    TEST_ASSERT_EQUAL_UINT32(1, status().rounds);
    TEST_ASSERT_EQUAL(AKA_WIFI_CONNECTING, status().state);
}

static void test_a_lost_network_starts_a_round_at_once(void)
{
    save("backup");
    connect_to("home");
    const int scans = fake.scans;
    fake_lost();
    TEST_ASSERT_EQUAL_INT(scans + 1, fake.scans);
    TEST_ASSERT_EQUAL_INT(1, fake.went_down);
    fake_in_reach("backup", NULL);
    fake_scanned();
    TEST_ASSERT_EQUAL_STRING("backup", fake.ssid);
}

static void test_with_nothing_in_reach_it_waits_thirty_seconds(void)
{
    save("home");
    fake_send(AKA_WIFI_MSG_CONNECT);
    fake_scanned();
    TEST_ASSERT_EQUAL_UINT32(0, status().rounds);
    fake_scanned();
    TEST_ASSERT_EQUAL_INT(0, fake.joins);
    TEST_ASSERT_EQUAL_INT(2, fake.scans);
    TEST_ASSERT_EQUAL(AKA_WIFI_FAIL_NOT_FOUND, status().failure);
    TEST_ASSERT_EQUAL_UINT32(AKA_WIFI_RETRY_MS, aka_wifi_core_deadline());
    fake_after(AKA_WIFI_RETRY_MS - 1);
    TEST_ASSERT_EQUAL_INT(2, fake.scans);
    fake_after(1);
    TEST_ASSERT_EQUAL_INT(3, fake.scans);
}

static void test_one_missed_scan_does_not_end_a_round(void)
{
    save("home");
    fake_send(AKA_WIFI_MSG_CONNECT);
    TEST_ASSERT_FALSE(fake.scan_longer);
    fake_scanned(); // missed
    TEST_ASSERT_TRUE(fake.scan_longer);
    TEST_ASSERT_EQUAL_UINT32(0, status().rounds);
    fake_in_reach("home", NULL);
    fake_scanned();
    TEST_ASSERT_EQUAL_STRING("home", fake.ssid);
    TEST_ASSERT_EQUAL_INT(6, fake.channel_asked);
}

static void test_a_network_that_is_there_is_tried_twice(void)
{
    save("home");
    fake_in_reach("home", NULL);
    fake_send(AKA_WIFI_MSG_CONNECT);
    fake_scanned();
    fake_down(AKA_WIFI_JOIN_NOT_FOUND);
    TEST_ASSERT_EQUAL_INT(2, fake.joins);
    TEST_ASSERT_EQUAL_INT(0, fake.channel_asked); // on all channels
    TEST_ASSERT_EQUAL_UINT32(0, status().rounds);
    fake_joined();
    TEST_ASSERT_EQUAL(AKA_WIFI_UP, status().state);
}

// Joined on channel 11, then switched off and on.
static void join_home_and_come_back(void)
{
    fake.channel = 11;
    connect_to("home");
    fake_send(AKA_WIFI_MSG_OFF);
    fake_send(AKA_WIFI_MSG_CONNECT);
}

static void test_the_last_network_is_joined_again_without_a_search(void)
{
    join_home_and_come_back();
    TEST_ASSERT_EQUAL_INT(1, fake.scans); // the first time only
    TEST_ASSERT_EQUAL_INT(2, fake.joins);
    TEST_ASSERT_EQUAL_INT(11, fake.channel_asked);
    fake_joined();
    TEST_ASSERT_EQUAL(AKA_WIFI_UP, status().state);
}

static void test_a_direct_join_that_fails_is_followed_by_a_search(void)
{
    join_home_and_come_back();
    fake_down(AKA_WIFI_JOIN_NOT_FOUND);
    TEST_ASSERT_EQUAL_INT(2, fake.scans);
    TEST_ASSERT_EQUAL_UINT32(0, status().rounds);
    fake_scanned();
    TEST_ASSERT_EQUAL_STRING("home", fake.ssid);
}

static void test_a_direct_join_with_no_answer_is_followed_by_a_search(void)
{
    save("backup");
    join_home_and_come_back();
    fake_after(AKA_WIFI_JOIN_TIMEOUT_MS);
    TEST_ASSERT_EQUAL_INT(2, fake.scans);
    fake_in_reach("home", "backup");
    fake.seen[0].channel = 11; // where it just did not answer
    fake_scanned();
    TEST_ASSERT_EQUAL_STRING("backup", fake.ssid); // not the silent one again
}

// Another access point of the same name, stronger and on another channel.
static void test_after_a_silence_another_channel_of_that_name_is_tried(void)
{
    join_home_and_come_back();
    fake_after(AKA_WIFI_JOIN_TIMEOUT_MS);
    fake_in_reach("home", NULL); // on channel 6, not 11
    fake_scanned();
    TEST_ASSERT_EQUAL_INT(3, fake.joins);
    TEST_ASSERT_EQUAL_INT(6, fake.channel_asked);
}

static void test_after_a_silence_a_weaker_access_point_of_that_name_is_tried(void)
{
    join_home_and_come_back();
    fake_after(AKA_WIFI_JOIN_TIMEOUT_MS);
    fake_in_reach("home", "home");
    fake.seen[0].channel = 11; // the silent one is still the strongest
    fake_scanned();
    TEST_ASSERT_EQUAL_INT(3, fake.joins);
    TEST_ASSERT_EQUAL_INT(6, fake.channel_asked);
}

static void test_a_silent_network_that_is_gone_is_not_tried_again_by_name(void)
{
    join_home_and_come_back();
    fake_after(AKA_WIFI_JOIN_TIMEOUT_MS);
    fake_in_reach("", NULL); // some neighbour hides its name
    fake_scanned();
    fake_scanned(); // the second look
    TEST_ASSERT_EQUAL_INT(2, fake.joins);
    TEST_ASSERT_EQUAL_UINT32(1, status().rounds);
}

static void test_a_password_refused_directly_is_not_tried_again_in_that_round(void)
{
    join_home_and_come_back();
    fake_refused();
    fake_scanned();
    TEST_ASSERT_EQUAL_INT(2, fake.joins);
    TEST_ASSERT_EQUAL(AKA_WIFI_FAIL_AUTH, status().failure);
    TEST_ASSERT_EQUAL_UINT32(1, status().rounds);
}

static void test_the_portals_join_is_tried_twice(void)
{
    fake_send(AKA_WIFI_MSG_SETUP_ON);
    fake_mode(false);
    choose("home", "password1");
    fake_down(AKA_WIFI_JOIN_NOT_FOUND);
    TEST_ASSERT_EQUAL_INT(2, fake.joins);
    fake_joined();
    TEST_ASSERT_FALSE(fake.ap);
}

static void test_a_join_that_does_not_answer_is_given_up(void)
{
    save("home");
    fake_in_reach("home", NULL);
    fake_send(AKA_WIFI_MSG_CONNECT);
    fake_scanned();
    fake_after(AKA_WIFI_JOIN_TIMEOUT_MS);
    TEST_ASSERT_EQUAL_INT(1, fake.leaves);
    TEST_ASSERT_EQUAL_UINT32(1, status().rounds);
}

static void test_an_absent_network_tried_by_name_is_still_not_in_reach(void)
{
    save("away");
    fake_in_reach("", NULL); // some neighbour hides its name
    fake_send(AKA_WIFI_MSG_CONNECT);
    fake_scanned();
    fake_scanned(); // the second look
    fake_down(AKA_WIFI_JOIN_NOT_FOUND);
    TEST_ASSERT_EQUAL(AKA_WIFI_FAIL_NOT_FOUND, status().failure);
}

static void test_a_join_that_fails_otherwise_is_not_called_out_of_reach(void)
{
    save("home");
    fake_in_reach("home", NULL);
    fake_send(AKA_WIFI_MSG_CONNECT);
    fake_scanned();
    fake_down(200);
    fake_down(200); // and once more
    TEST_ASSERT_EQUAL(AKA_WIFI_FAIL_OTHER, status().failure);
}

static void test_a_hidden_network_is_tried_when_a_nameless_one_is_seen(void)
{
    save("hidden");
    fake_in_reach("", NULL);
    fake_send(AKA_WIFI_MSG_CONNECT);
    fake_scanned();
    fake_scanned(); // the second look
    TEST_ASSERT_EQUAL_STRING("hidden", fake.ssid);
}

static void test_a_forgotten_network_is_left(void)
{
    connect_to("home");
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_forget_all());
    fake_send(AKA_WIFI_MSG_SAVED);
    TEST_ASSERT_EQUAL_INT(1, fake.leaves);
    TEST_ASSERT_EQUAL_INT(1, fake.went_down);
    TEST_ASSERT_TRUE(logged("no saved network"));
}

static void test_modem_sleep_is_off_while_something_streams(void)
{
    connect_to("home");
    const aka_wifi_msg_t on = {.type = AKA_WIFI_MSG_STREAM, .flag = true};
    const aka_wifi_msg_t off = {.type = AKA_WIFI_MSG_STREAM, .flag = false};
    aka_wifi_core_handle(&on, fake_now);
    TEST_ASSERT_FALSE(fake.power_save);
    aka_wifi_core_handle(&off, fake_now);
    TEST_ASSERT_TRUE(fake.power_save);
}

static void test_setup_opens_an_access_point_with_a_new_password(void)
{
    fake_send(AKA_WIFI_MSG_SETUP_ON);
    TEST_ASSERT_TRUE(fake.ap);
    TEST_ASSERT_EQUAL_STRING("aka_walkman-BEEF", fake.screen);
    TEST_ASSERT_EQUAL_UINT(8, strlen(fake.ap_pass));
    TEST_ASSERT_TRUE(logged("ap ssid=aka_walkman-BEEF"));
    TEST_ASSERT_FALSE(logged(fake.ap_pass));
    char first[16];
    strcpy(first, fake.ap_pass);
    fake_send(AKA_WIFI_MSG_SETUP_OFF);
    TEST_ASSERT_FALSE(fake.radio);
    TEST_ASSERT_EQUAL_STRING("", fake.screen);
    fake_send(AKA_WIFI_MSG_SETUP_ON);
    TEST_ASSERT_TRUE(strcmp(first, fake.ap_pass) != 0);
}

static void test_the_portals_choice_is_saved_once_joined_and_setup_ends(void)
{
    fake_send(AKA_WIFI_MSG_SETUP_ON);
    fake_mode(false);
    choose("home", "password1");
    TEST_ASSERT_EQUAL_STRING("home", fake.ssid);
    TEST_ASSERT_TRUE(fake.ap);
    fake_joined();
    TEST_ASSERT_FALSE(fake.ap);
    TEST_ASSERT_EQUAL_INT(1, fake.leave_setup);
    aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX];
    TEST_ASSERT_EQUAL_INT(1, aka_wifi_store_list(out));
    // The mode goes back to local: the player stays joined.
    fake_send(AKA_WIFI_MSG_SETUP_OFF);
    fake_mode(false);
    TEST_ASSERT_EQUAL(AKA_WIFI_UP, status().state);
    fake_mode(true);
    TEST_ASSERT_FALSE(fake.radio);
}

static void test_a_wrong_password_in_the_portal_keeps_it_open_and_saves_nothing(void)
{
    fake_send(AKA_WIFI_MSG_SETUP_ON);
    choose("home", "password1");
    fake_refused();
    TEST_ASSERT_TRUE(fake.ap);
    TEST_ASSERT_TRUE(logged("auth failed"));
    aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX];
    TEST_ASSERT_EQUAL_INT(0, aka_wifi_store_list(out));
}

static void test_setup_leaves_the_network_it_was_on(void)
{
    connect_to("home");
    fake_send(AKA_WIFI_MSG_SETUP_ON);
    TEST_ASSERT_EQUAL_INT(1, fake.leaves);
    TEST_ASSERT_EQUAL_INT(1, fake.went_down);
    TEST_ASSERT_TRUE(fake.ap);
}

static void test_wifi_off_during_setup_ends_the_setup_mode(void)
{
    fake_send(AKA_WIFI_MSG_SETUP_ON);
    fake_send(AKA_WIFI_MSG_OFF);
    TEST_ASSERT_FALSE(fake.ap);
    TEST_ASSERT_FALSE(fake.radio);
    TEST_ASSERT_EQUAL_INT(1, fake.leave_setup);
}

static void test_a_network_mode_with_nothing_saved_opens_the_portal(void)
{
    fake_reason(AKA_WIFI_MSG_ACQUIRE, "radio");
    TEST_ASSERT_FALSE(fake.ap); // local mode: a background job opens nothing
    fake_mode(true);
    TEST_ASSERT_TRUE(fake.ap);
    choose("home", "password1");
    fake_joined();
    TEST_ASSERT_FALSE(fake.ap);
    TEST_ASSERT_EQUAL_INT(0, fake.leave_setup);
    TEST_ASSERT_EQUAL(AKA_WIFI_UP, status().state);
}

static void test_connect_with_nothing_saved_says_so(void)
{
    fake_send(AKA_WIFI_MSG_CONNECT);
    TEST_ASSERT_EQUAL_STRING("No saved Wi-Fi", fake.notice);
    TEST_ASSERT_EQUAL(AKA_WIFI_FAIL_NO_NETWORKS, status().failure);
}

static void test_a_radio_that_does_not_start_is_tried_again_later(void)
{
    save("home");
    fake.radio_result = ESP_ERR_NO_MEM;
    fake_send(AKA_WIFI_MSG_CONNECT);
    TEST_ASSERT_EQUAL(AKA_WIFI_OFF, status().state);
    TEST_ASSERT_EQUAL_UINT32(1, status().rounds);
    fake.radio_result = ESP_OK;
    fake_after(AKA_WIFI_RETRY_MS);
    TEST_ASSERT_EQUAL_INT(1, fake.radio_on);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_no_light_sleep_from_before_the_start_until_wifi_is_off);
    RUN_TEST(test_no_light_sleep_while_a_failed_start_waits_to_be_retried);
    RUN_TEST(test_two_holds_start_the_radio_once_and_the_last_release_stops_it);
    RUN_TEST(test_the_same_reason_holds_twice_and_a_stranger_releases_nothing);
    RUN_TEST(test_wifi_connect_lasts_until_the_mode_changes);
    RUN_TEST(test_wifi_off_ends_holds_until_one_is_taken_again);
    RUN_TEST(test_joins_the_most_recently_used_network_that_is_there);
    RUN_TEST(test_a_refused_password_is_reported_and_the_next_network_tried);
    RUN_TEST(test_a_lost_network_starts_a_round_at_once);
    RUN_TEST(test_with_nothing_in_reach_it_waits_thirty_seconds);
    RUN_TEST(test_one_missed_scan_does_not_end_a_round);
    RUN_TEST(test_a_network_that_is_there_is_tried_twice);
    RUN_TEST(test_the_last_network_is_joined_again_without_a_search);
    RUN_TEST(test_a_direct_join_that_fails_is_followed_by_a_search);
    RUN_TEST(test_a_direct_join_with_no_answer_is_followed_by_a_search);
    RUN_TEST(test_after_a_silence_another_channel_of_that_name_is_tried);
    RUN_TEST(test_after_a_silence_a_weaker_access_point_of_that_name_is_tried);
    RUN_TEST(test_a_silent_network_that_is_gone_is_not_tried_again_by_name);
    RUN_TEST(test_a_password_refused_directly_is_not_tried_again_in_that_round);
    RUN_TEST(test_the_portals_join_is_tried_twice);
    RUN_TEST(test_a_join_that_does_not_answer_is_given_up);
    RUN_TEST(test_an_absent_network_tried_by_name_is_still_not_in_reach);
    RUN_TEST(test_a_join_that_fails_otherwise_is_not_called_out_of_reach);
    RUN_TEST(test_a_hidden_network_is_tried_when_a_nameless_one_is_seen);
    RUN_TEST(test_a_forgotten_network_is_left);
    RUN_TEST(test_modem_sleep_is_off_while_something_streams);
    RUN_TEST(test_setup_opens_an_access_point_with_a_new_password);
    RUN_TEST(test_the_portals_choice_is_saved_once_joined_and_setup_ends);
    RUN_TEST(test_a_wrong_password_in_the_portal_keeps_it_open_and_saves_nothing);
    RUN_TEST(test_setup_leaves_the_network_it_was_on);
    RUN_TEST(test_wifi_off_during_setup_ends_the_setup_mode);
    RUN_TEST(test_a_network_mode_with_nothing_saved_opens_the_portal);
    RUN_TEST(test_connect_with_nothing_saved_says_so);
    RUN_TEST(test_a_radio_that_does_not_start_is_tried_again_later);
    return UNITY_END();
}
