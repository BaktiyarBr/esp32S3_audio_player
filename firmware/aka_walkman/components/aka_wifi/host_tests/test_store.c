// The saved networks and the hiding of passwords (E-5).
#include <stdio.h>
#include <string.h>

#include "aka_wifi_mask.h"
#include "fake_wifi.h"
#include "unity.h"

#define LONGEST "123456789012345678901234567890123456789012345678901234567890123"
#define TOO_LONG LONGEST "4"

static char echoed[512]; // what reached the terminal
static char redrawn[300];

// The console's own echo, behind the wrapper.
void __real_aka_console_out_input(const char *typed, const char *added)
{
    snprintf(redrawn, sizeof(redrawn), "%s", typed);
    strncat(echoed, added, sizeof(echoed) - strlen(echoed) - 1);
}

void setUp(void)
{
    fake_reset();
    echoed[0] = '\0';
}

void tearDown(void) {}

static int list(aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX])
{
    return aka_wifi_store_list(out);
}

static void add(const char *ssid)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_add(ssid, "password1"));
}

static void test_keeps_eight_and_the_ninth_replaces_the_one_unused_longest(void)
{
    const char *const names[] = {"n1", "n2", "n3", "n4", "n5", "n6", "n7", "n8"};
    for (int i = 0; i < 8; i++) {
        add(names[i]);
    }
    aka_wifi_store_used("n1"); // n2 is now the one unused longest
    add("n9");
    aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX];
    TEST_ASSERT_EQUAL_INT(8, list(out));
    TEST_ASSERT_EQUAL_STRING("n9", out[0].ssid);
    TEST_ASSERT_EQUAL_STRING("n1", out[1].ssid);
    for (int i = 0; i < 8; i++) {
        TEST_ASSERT_TRUE(strcmp(out[i].ssid, "n2") != 0);
    }
}

static void test_adding_a_saved_name_changes_its_password_only(void)
{
    add("home");
    add("work");
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_add("home", "another password"));
    aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX];
    TEST_ASSERT_EQUAL_INT(2, list(out));
    TEST_ASSERT_EQUAL_STRING("home", out[0].ssid);
    TEST_ASSERT_EQUAL_STRING("another password", out[0].pass);
}

static void test_the_newest_one_is_not_written_again(void)
{
    add("home");
    const int writes = fake.settings_writes;
    aka_wifi_store_used("home");
    aka_wifi_store_used("elsewhere");
    TEST_ASSERT_EQUAL_INT(writes, fake.settings_writes);
}

static void test_rejects_what_cannot_be_a_network(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_wifi_store_add("home", TOO_LONG));
    TEST_ASSERT_EQUAL_STRING("password too long", aka_wifi_network_invalid("home", TOO_LONG));
    TEST_ASSERT_EQUAL_STRING("password too short", aka_wifi_network_invalid("home", "1234567"));
    TEST_ASSERT_EQUAL_STRING("bad ssid", aka_wifi_network_invalid("", "password1"));
    TEST_ASSERT_EQUAL_STRING("bad ssid",
                             aka_wifi_network_invalid("123456789012345678901234567890123", ""));
    TEST_ASSERT_EQUAL_STRING("bad password", aka_wifi_network_invalid("a", "pass\nword"));
    TEST_ASSERT_NULL(aka_wifi_network_invalid("home", LONGEST));
    TEST_ASSERT_NULL(aka_wifi_network_invalid("open cafe", ""));
    aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX];
    TEST_ASSERT_EQUAL_INT(0, list(out));
}

static void test_keeps_the_channel_of_one_network_until_it_is_forgotten(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_add("one", "password1"));
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_add("two", "password1"));
    aka_wifi_store_set_channel("one", 11);
    TEST_ASSERT_EQUAL_INT(11, aka_wifi_store_channel("one"));
    TEST_ASSERT_EQUAL_INT(0, aka_wifi_store_channel("two"));
    aka_wifi_store_set_channel("unsaved", 5);
    TEST_ASSERT_EQUAL_INT(0, aka_wifi_store_channel("unsaved"));
    const int writes = fake.settings_writes;
    aka_wifi_store_set_channel("one", 11); // no flash write for the same
    aka_wifi_store_set_channel("one", 0);
    TEST_ASSERT_EQUAL_INT(writes, fake.settings_writes);
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_forget(2)); // "one" is older
    TEST_ASSERT_EQUAL_INT(0, aka_wifi_store_channel("one"));
    aka_wifi_store_set_channel("two", 3);
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_forget_all());
    TEST_ASSERT_EQUAL_INT(0, aka_wifi_store_channel("two"));
}

static void test_forgets_by_the_number_in_the_list_and_all(void)
{
    add("first");
    add("second");
    add("third");
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_wifi_store_forget(4));
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_wifi_store_forget(0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_forget(2));
    aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX];
    TEST_ASSERT_EQUAL_INT(2, list(out));
    TEST_ASSERT_EQUAL_STRING("third", out[0].ssid);
    TEST_ASSERT_EQUAL_STRING("first", out[1].ssid);
    TEST_ASSERT_EQUAL(ESP_OK, aka_wifi_store_forget_all());
    TEST_ASSERT_EQUAL_INT(0, list(out));
}

static void masked(const char *line, const char *want)
{
    char out[300];
    aka_wifi_mask_line(line, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING(want, out);
}

static void test_a_line_with_a_password_shows_stars(void)
{
    masked("wifi add home secretpw", "wifi add home ***");
    masked("  wifi  add \"my net\" \"two words\"", "  wifi  add ***");
    // A forgotten quote, or a mistyped verb, gives nothing away either.
    masked("wifi add \"my net secretpw", "wifi add ***");
    masked("wifi add my\"net secretpw", "wifi add my***");
    masked("wifi \"add home secretpw", "wifi \"add home ***");
    masked("wifi ad home secretpw", "wifi ad ***");
    masked("wifi home secretpw", "wifi home ***");
    masked("wifi addhome secretpw", "wifi addhome ***");
    masked("wifiadd home secretpw", "wifiadd ***");
    masked("wifi connect home secretpw", "wifi connect ***");
    masked("wifi status secretpw", "wifi status ***");
    masked("wifi forget 1 secretpw", "wifi forget 1 ***");
    masked("\"wifi\" \"add\" home secretpw", "\"wifi\" \"add\" home ***");
    masked("wifi add home", "wifi add home");
    masked("wifi add home ", "wifi add home ");
    masked("wifi forget all", "wifi forget all");
    masked("settings set wifi_on 1", "settings set wifi_on 1");
}

// As the console echoes: the whole line so far, and what was added to it.
static void type(const char *line)
{
    char typed[300] = "";
    for (size_t i = 0; line[i] != '\0'; i++) {
        typed[i] = line[i];
        const char added[] = {line[i], '\0'};
        __wrap_aka_console_out_input(typed, added);
    }
}

static void test_the_echo_never_holds_the_password(void)
{
    type("wifi add home secretpw");
    TEST_ASSERT_EQUAL_STRING("wifi add home ***", echoed);
    TEST_ASSERT_EQUAL_STRING("wifi add home ***", redrawn);
    TEST_ASSERT_NULL(strstr(echoed, "secret"));
    __wrap_aka_console_out_input("wifi add home secretpw", ""); // the prompt again
    TEST_ASSERT_EQUAL_STRING("wifi add home ***", redrawn);
}

static void test_erasing_keeps_the_stars_until_the_password_is_gone(void)
{
    type("wifi add h ab");
    echoed[0] = '\0';
    __wrap_aka_console_out_input("wifi add h a", "\b \b");
    TEST_ASSERT_EQUAL_STRING("", echoed);
    __wrap_aka_console_out_input("wifi add h ", "\b \b");
    TEST_ASSERT_EQUAL_STRING("\b \b\b \b\b \b", echoed);
    echoed[0] = '\0';
    __wrap_aka_console_out_input("wifi add h", "\b \b");
    TEST_ASSERT_EQUAL_STRING("\b \b", echoed);
}

static void test_a_forgotten_quote_echoes_no_password(void)
{
    type("wifi add \"my net secretpw");
    TEST_ASSERT_EQUAL_STRING("wifi add ***", echoed);
    TEST_ASSERT_EQUAL_STRING("wifi add ***", redrawn);
}

static void test_other_lines_are_echoed_as_typed(void)
{
    type("wifi status");
    TEST_ASSERT_EQUAL_STRING("wifi status", echoed);
}

static void test_writes_an_address(void)
{
    char ip[16];
    aka_wifi_ip_text(0x2a01a8c0, ip, sizeof(ip));
    TEST_ASSERT_EQUAL_STRING("192.168.1.42", ip);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_keeps_eight_and_the_ninth_replaces_the_one_unused_longest);
    RUN_TEST(test_adding_a_saved_name_changes_its_password_only);
    RUN_TEST(test_the_newest_one_is_not_written_again);
    RUN_TEST(test_rejects_what_cannot_be_a_network);
    RUN_TEST(test_keeps_the_channel_of_one_network_until_it_is_forgotten);
    RUN_TEST(test_forgets_by_the_number_in_the_list_and_all);
    RUN_TEST(test_a_line_with_a_password_shows_stars);
    RUN_TEST(test_the_echo_never_holds_the_password);
    RUN_TEST(test_erasing_keeps_the_stars_until_the_password_is_gone);
    RUN_TEST(test_a_forgotten_quote_echoes_no_password);
    RUN_TEST(test_other_lines_are_echoed_as_typed);
    RUN_TEST(test_writes_an_address);
    return UNITY_END();
}
