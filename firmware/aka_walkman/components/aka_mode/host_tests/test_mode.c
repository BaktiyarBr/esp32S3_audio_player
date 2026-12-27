// The mode switching with fake stacks, a fake port and a fake console.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_mode_priv.h"
#include "host_log.h"
#include "unity.h"

#define MB (1024u * 1024u)

// ---------------- fake port ----------------

static char trace[1024];
static size_t free_psram;
static size_t free_internal;
static uint32_t clock_ms;
static uint32_t waited_ms;       // the limit the manager gave a stop
static const char *hung;         // this stack's stop_fn does not return
static const char *failing;      // this stack's start_fn fails
static esp_err_t failure;        // with this
static int lock_depth;
static int guard_depth;
static const char *no_stop_task; // there is no memory for this stack's

static void note(const char *what, const char *name)
{
    const size_t used = strlen(trace);
    snprintf(trace + used, sizeof(trace) - used, "%s %s;", what, name);
}

void aka_mode_port_lock(void)
{
    TEST_ASSERT_EQUAL_INT(0, lock_depth++);
}

void aka_mode_port_unlock(void)
{
    lock_depth--;
}

void aka_mode_port_enter(void)
{
    TEST_ASSERT_EQUAL_INT(0, guard_depth++);
}

void aka_mode_port_exit(void)
{
    guard_depth--;
}

bool aka_mode_port_prepare_stop(aka_mode_stack_t *stack)
{
    TEST_ASSERT_NULL(stack->stop_task); // never two
    if (no_stop_task != NULL && strcmp(stack->name, no_stop_task) == 0) {
        return false;
    }
    stack->stop_task = stack;
    return true;
}

void aka_mode_port_discard_stop(aka_mode_stack_t *stack)
{
    TEST_ASSERT_NOT_NULL(stack->stop_task);
    stack->stop_task = NULL;
}

uint32_t aka_mode_port_now_ms(void)
{
    return clock_ms;
}

size_t aka_mode_port_free_psram(void)
{
    return free_psram;
}

size_t aka_mode_port_free_internal(void)
{
    return free_internal;
}

void aka_mode_port_pause_player(void)
{
    note("pause", "player");
}

bool aka_mode_port_stop(aka_mode_stack_t *stack, uint32_t timeout_ms)
{
    note("stop", stack->name);
    TEST_ASSERT_NOT_NULL(stack->stop_task); // made before its start
    stack->stop_task = NULL;
    waited_ms = timeout_ms;
    if (hung != NULL && strcmp(stack->name, hung) == 0) {
        stack->stop_pending = true;
        clock_ms += timeout_ms;
        return false;
    }
    (void)stack->stop();
    return true;
}

void aka_mode_port_settle(void)
{
}

void aka_mode_port_store(const char *name)
{
    note("store", name);
}

void aka_mode_port_changed(const char *old_name, const char *new_name)
{
    (void)old_name;
    note("changed", new_name);
}

// ---------------- fake console ----------------

static const aka_console_cmd_t *mode_cmd;
static char reason[128];

void aka_console_register(aka_console_cmd_t *cmd)
{
    mode_cmd = cmd;
}

esp_err_t aka_console_fail(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(reason, sizeof(reason), format, args);
    va_end(args);
    return ESP_FAIL;
}

static esp_err_t command(const char *a, const char *b)
{
    char name[] = "mode";
    char first[32];
    char second[32];
    snprintf(first, sizeof(first), "%s", a);
    snprintf(second, sizeof(second), "%s", b != NULL ? b : "");
    char *argv[] = {name, first, b != NULL ? second : NULL, NULL};
    reason[0] = '\0';
    return mode_cmd->fn(b != NULL ? 3 : 2, argv);
}

// ---------------- fake stacks ----------------

static esp_err_t started(const char *name)
{
    note("start", name);
    return failing != NULL && strcmp(name, failing) == 0 ? failure : ESP_OK;
}

#define FAKE(id, name, ...)                                                  \
    static esp_err_t start_##id(void) { return started(name); }              \
    static esp_err_t stop_##id(void) { return ESP_OK; }                      \
    AKA_MODE_STACK(name, start_##id, stop_##id, __VA_ARGS__)

FAKE(a, "a", {0});
FAKE(b, "b", {.usb_otg = true});
FAKE(c, "c", {.usb_otg = true});
FAKE(d, "d", {.wifi = true});
FAKE(e, "e", {.wifi = true});
FAKE(big, "netclient:big", {.psram_mb = 4});
FAKE(big2, "netclient:big2", {.psram_mb = 4});
FAKE(ram, "ram", {.internal_kb = 100});

static esp_err_t dummy_ok(void)
{
    return ESP_OK;
}

aka_mode_stack_t *aka_mode_port_dummy(void)
{
    static aka_mode_stack_t dummy = {.name = "test", .start = dummy_ok, .stop = dummy_ok};
    return &dummy;
}

// ---------------- tests ----------------

void setUp(void)
{
    aka_mode_reset();
    aka_host_log_reset();
    trace[0] = '\0';
    free_psram = 8 * MB;
    free_internal = 200 * 1024;
    clock_ms = 0;
    waited_ms = 0;
    hung = NULL;
    failing = NULL;
    lock_depth = 0;
    guard_depth = 0;
    no_stop_task = NULL;
    for (const aka_mode_stack_t *stack = aka_mode_next(NULL); stack != NULL;
         stack = aka_mode_next(stack)) {
        aka_mode_find(stack->name)->stop_task = NULL;
    }
    aka_mode_port_dummy()->stop_task = NULL;
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_INT(0, lock_depth);
}

static void go(const char *name)
{
    TEST_ASSERT_EQUAL(AKA_MODE_OK, aka_mode_set(name));
    trace[0] = '\0';
}

static void assert_logged(const char *text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(aka_host_log_text(), text), text);
}

static void test_boot_is_local_and_list_is_sorted(void)
{
    TEST_ASSERT_EQUAL_STRING("local", aka_mode_current());
    const aka_mode_stack_t *stack = aka_mode_next(NULL);
    const aka_mode_stack_t *next = aka_mode_next(stack);
    for (; next != NULL; stack = next, next = aka_mode_next(next)) {
        TEST_ASSERT_LESS_THAN_INT(0, strcmp(stack->name, next->name));
    }
    TEST_ASSERT_NOT_NULL(aka_mode_find("local"));
    TEST_ASSERT_NULL(aka_mode_find("test"));
}

static void test_old_stops_before_new_starts(void)
{
    go("a");
    TEST_ASSERT_EQUAL(AKA_MODE_OK, aka_mode_set("b"));
    TEST_ASSERT_EQUAL_STRING("pause player;stop a;start b;store b;changed b;", trace);
    TEST_ASSERT_EQUAL_STRING("b", aka_mode_current());
    assert_logged("I mode: a -> b ok free_int=204800 free_psram=8388608 ms=0");
}

static void test_same_mode_is_only_stored(void)
{
    TEST_ASSERT_EQUAL(AKA_MODE_OK, aka_mode_set("local"));
    TEST_ASSERT_EQUAL_STRING("store local;", trace);
    assert_logged("mode: local -> local ok");
}

static void test_unknown_mode(void)
{
    TEST_ASSERT_EQUAL(AKA_MODE_UNKNOWN, aka_mode_set("nope"));
    TEST_ASSERT_EQUAL(AKA_MODE_UNKNOWN, aka_mode_set(NULL));
    TEST_ASSERT_EQUAL(ESP_FAIL, command("set", "nope"));
    TEST_ASSERT_EQUAL_STRING("unknown mode", reason);
    TEST_ASSERT_EQUAL_STRING("", trace);
}

static void test_not_enough_psram_keeps_the_old_mode(void)
{
    go("a");
    free_psram = 3 * MB;
    TEST_ASSERT_EQUAL(ESP_FAIL, command("set", "netclient:big"));
    TEST_ASSERT_EQUAL_STRING("no memory", reason);
    TEST_ASSERT_EQUAL_STRING("", trace); // not even paused
    TEST_ASSERT_EQUAL_STRING("a", aka_mode_current());
}

static void test_not_enough_internal_ram_keeps_the_old_mode(void)
{
    free_internal = 99 * 1024;
    TEST_ASSERT_EQUAL(AKA_MODE_NO_MEMORY, aka_mode_set("ram"));
    TEST_ASSERT_EQUAL_STRING("", trace);
    free_internal = 100 * 1024;
    TEST_ASSERT_EQUAL(AKA_MODE_OK, aka_mode_set("ram"));
}

// The old stack's memory counts as free for the first check; here it does not
// come back, so the second check fails and the old stack is started again.
static void test_memory_that_does_not_come_back(void)
{
    go("netclient:big");
    free_psram = 1 * MB;
    TEST_ASSERT_EQUAL(AKA_MODE_NO_MEMORY, aka_mode_set("netclient:big2"));
    TEST_ASSERT_EQUAL_STRING("pause player;stop netclient:big;start netclient:big;", trace);
    TEST_ASSERT_EQUAL_STRING("netclient:big", aka_mode_current());
}

static void test_failed_start_brings_the_old_one_back(void)
{
    go("a");
    failing = "b";
    failure = ESP_ERR_NO_MEM;
    TEST_ASSERT_EQUAL(AKA_MODE_NO_MEMORY, aka_mode_set("b"));
    TEST_ASSERT_EQUAL_STRING("pause player;stop a;start b;start a;", trace);
    TEST_ASSERT_EQUAL_STRING("a", aka_mode_current());
    failure = ESP_FAIL;
    TEST_ASSERT_EQUAL(AKA_MODE_START_FAILED, aka_mode_set("b"));
}

static void test_old_one_that_does_not_start_again(void)
{
    go("netclient:big");
    free_psram = 1 * MB; // too little for big2 once big has stopped
    failing = "netclient:big";
    failure = ESP_FAIL;
    TEST_ASSERT_EQUAL(AKA_MODE_NO_MEMORY, aka_mode_set("netclient:big2"));
    TEST_ASSERT_EQUAL_STRING(
        "pause player;stop netclient:big;start netclient:big;store local;changed local;", trace);
    TEST_ASSERT_EQUAL_STRING("local", aka_mode_current());
}

static void test_stuck_stop_is_left_after_5_s(void)
{
    go("a");
    hung = "a";
    TEST_ASSERT_EQUAL(AKA_MODE_OK, aka_mode_set("b"));
    TEST_ASSERT_EQUAL_UINT32(5000, waited_ms);
    TEST_ASSERT_EQUAL_STRING("b", aka_mode_current());
    assert_logged("W mode: warn stop timeout name=a");
    assert_logged("ms=5000");

    // Not again while the old call is still in there.
    TEST_ASSERT_EQUAL(AKA_MODE_STUCK, aka_mode_set("a"));
    TEST_ASSERT_EQUAL_STRING("b", aka_mode_current());
    aka_mode_find("a")->stop_pending = false; // it returned after all
    TEST_ASSERT_EQUAL(AKA_MODE_OK, aka_mode_set("a"));
}

static void test_usb_stays_with_a_stuck_stack(void)
{
    go("c");
    hung = "c";
    TEST_ASSERT_EQUAL(ESP_FAIL, command("set", "b"));
    TEST_ASSERT_EQUAL_STRING("usb busy", reason);
    TEST_ASSERT_NULL(strstr(trace, "start b"));
    TEST_ASSERT_EQUAL_STRING("local", aka_mode_current());

    trace[0] = '\0';
    TEST_ASSERT_EQUAL(AKA_MODE_USB_BUSY, aka_mode_set("b"));
    TEST_ASSERT_EQUAL_STRING("", trace);
    TEST_ASSERT_EQUAL(AKA_MODE_OK, aka_mode_set("a")); // needs no USB
}

static void test_wifi_stays_with_a_stuck_stack(void)
{
    go("d");
    hung = "d";
    TEST_ASSERT_EQUAL(AKA_MODE_WIFI_BUSY, aka_mode_set("e"));
    TEST_ASSERT_EQUAL_STRING("local", aka_mode_current());
}

static void test_no_stop_task_no_start(void)
{
    go("a");
    no_stop_task = "b";
    TEST_ASSERT_EQUAL(AKA_MODE_NO_MEMORY, aka_mode_set("b"));
    TEST_ASSERT_EQUAL_STRING("pause player;stop a;start a;", trace);
    TEST_ASSERT_EQUAL_STRING("a", aka_mode_current());
}

static void test_requests_are_merged(void)
{
    TEST_ASSERT_TRUE(aka_mode_ask(aka_mode_find("a")));   // start the task
    TEST_ASSERT_FALSE(aka_mode_ask(aka_mode_find("b")));  // it is on its way
    TEST_ASSERT_EQUAL_PTR(aka_mode_find("b"), aka_mode_take()); // the last one
    TEST_ASSERT_FALSE(aka_mode_ask(aka_mode_find("d")));  // during that switch
    TEST_ASSERT_EQUAL_PTR(aka_mode_find("d"), aka_mode_take());
    TEST_ASSERT_NULL(aka_mode_take()); // the task ends
    TEST_ASSERT_TRUE(aka_mode_ask(aka_mode_find("a")));
    TEST_ASSERT_FALSE(aka_mode_ask(aka_mode_find("b"))); // while the task is made
    TEST_ASSERT_EQUAL_PTR(aka_mode_find("b"), aka_mode_ask_failed());
    TEST_ASSERT_TRUE(aka_mode_ask(aka_mode_find("a")));
}

static void test_ble_ok_of_the_mode(void)
{
    TEST_ASSERT_TRUE(aka_mode_ble_ok());
    go("a");
    TEST_ASSERT_FALSE(aka_mode_ble_ok());
}

static void test_boot_target(void)
{
    TEST_ASSERT_EQUAL_STRING("local", aka_mode_boot_target("local", "a"));
    TEST_ASSERT_EQUAL_STRING("a", aka_mode_boot_target("last", "a"));
    TEST_ASSERT_EQUAL_STRING("b", aka_mode_boot_target("b", "a"));
    TEST_ASSERT_EQUAL_STRING("local", aka_mode_boot_target("last", "gone"));
    assert_logged("W mode: boot mode not there name=gone");
}

static void test_test_cycle(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, command("test-cycle", "10"));
    TEST_ASSERT_EQUAL_STRING("local", aka_mode_current());
    TEST_ASSERT_NULL(strstr(trace, "store"));
    assert_logged("local -> test ok");
    assert_logged("test -> local ok");
    TEST_ASSERT_EQUAL(ESP_FAIL, command("test-cycle", "0"));
    TEST_ASSERT_EQUAL(ESP_FAIL, command("test-cycle", "x"));
    go("a");
    TEST_ASSERT_EQUAL(ESP_FAIL, command("test-cycle", NULL));
    TEST_ASSERT_EQUAL_STRING("only from local", reason);
}

static void test_get_and_list_commands(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, command("list", NULL));
    TEST_ASSERT_EQUAL(ESP_OK, command("get", NULL));
    TEST_ASSERT_EQUAL(ESP_FAIL, command("bogus", NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_boot_is_local_and_list_is_sorted);
    RUN_TEST(test_old_stops_before_new_starts);
    RUN_TEST(test_same_mode_is_only_stored);
    RUN_TEST(test_unknown_mode);
    RUN_TEST(test_not_enough_psram_keeps_the_old_mode);
    RUN_TEST(test_not_enough_internal_ram_keeps_the_old_mode);
    RUN_TEST(test_memory_that_does_not_come_back);
    RUN_TEST(test_failed_start_brings_the_old_one_back);
    RUN_TEST(test_old_one_that_does_not_start_again);
    RUN_TEST(test_stuck_stop_is_left_after_5_s);
    RUN_TEST(test_usb_stays_with_a_stuck_stack);
    RUN_TEST(test_wifi_stays_with_a_stuck_stack);
    RUN_TEST(test_no_stop_task_no_start);
    RUN_TEST(test_requests_are_merged);
    RUN_TEST(test_ble_ok_of_the_mode);
    RUN_TEST(test_boot_target);
    RUN_TEST(test_test_cycle);
    RUN_TEST(test_get_and_list_commands);
    return UNITY_END();
}
