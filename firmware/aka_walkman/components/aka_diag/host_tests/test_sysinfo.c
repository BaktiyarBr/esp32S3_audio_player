// The system information's text, the records kept over a reset and the choice
// of the task that stalled.
#include <string.h>

#include "aka_diag_priv.h"
#include "unity.h"

static struct {
    esp_err_t result;
    uint64_t free_bytes;
    int lengthened; // times the watchdog was made to wait longer
    bool long_now;
    bool read_while_long;
    int reads;
} card;

esp_err_t aka_diag_port_free_bytes(uint64_t *out)
{
    card.reads++;
    card.read_while_long = card.long_now;
    *out = card.free_bytes;
    return card.result;
}

void aka_diag_wdt_allow_long(bool on)
{
    card.lengthened += on ? 1 : 0;
    card.long_now = on;
}

void setUp(void)
{
    memset(&card, 0, sizeof(card));
    card.result = ESP_OK;
    card.free_bytes = 5ull * 1024 * 1024 * 1024;
    aka_diag_free_space_new_card();
}

void tearDown(void)
{
}

static const aka_diag_sysinfo_t INFO = {
    .fw = "1.2.3",
    .built = "Dec 27 2026 10:11:12",
    .chip_major = 0,
    .chip_minor = 2,
    .flash_mb = 32,
    .psram_mb = 16,
    .sd_free_mb = 12345,
    .batt_mv = 3912,
    .batt_pct = 80,
    .uptime_s = 3725,
    .codec = "FLAC 24/96",
    .dac_on = true,
    .rate = 96000,
    .bits = 24,
    .volume_db = -30.0f,
    .gain = "high",
    .headphones = true,
};

static void test_console_lines(void)
{
    static const char *const EXPECTED[AKA_DIAG_SYSINFO_LINES] = {
        "sysinfo: fw=1.2.3",
        "sysinfo: built=Dec 27 2026 10:11:12",
        "sysinfo: sd_free_mb=12345",
        "sysinfo: batt_mv=3912",
        "sysinfo: batt_pct=80",
        "sysinfo: chip=ESP32-S3 rev=0.2",
        "sysinfo: flash_mb=32",
        "sysinfo: psram_mb=16",
        "sysinfo: uptime_s=3725",
        "sysinfo: codec=FLAC 24/96",
        "sysinfo: dac=on rate=96000 bits=24 gain=high volume_db=-30.0 hp=plugged",
    };
    char line[128];
    for (int i = 0; i < AKA_DIAG_SYSINFO_LINES; i++) {
        TEST_ASSERT_TRUE(aka_diag_sysinfo_line(&INFO, i, line, sizeof(line)));
        TEST_ASSERT_EQUAL_STRING(EXPECTED[i], line);
    }
    TEST_ASSERT_FALSE(aka_diag_sysinfo_line(&INFO, AKA_DIAG_SYSINFO_LINES, line, sizeof(line)));
}

static aka_diag_sysinfo_t unknown(void)
{
    aka_diag_sysinfo_t info = INFO;
    info.sd_free_mb = AKA_DIAG_UNKNOWN;
    info.batt_mv = AKA_DIAG_UNKNOWN;
    info.batt_pct = AKA_DIAG_UNKNOWN;
    info.dac_on = false;
    return info;
}

static void test_missing_values(void)
{
    const aka_diag_sysinfo_t info = unknown();
    char line[128];
    aka_diag_sysinfo_line(&info, 2, line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("sysinfo: sd_free_mb=n/a", line);
    aka_diag_sysinfo_line(&info, 3, line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("sysinfo: batt_mv=n/a", line);
    aka_diag_sysinfo_line(&info, 10, line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("sysinfo: dac=off", line);
    aka_diag_sysinfo_row(&info, 2, line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("SD free n/a", line);
    aka_diag_sysinfo_row(&info, 3, line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("Battery n/a", line);
    aka_diag_sysinfo_row(&info, 8, line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("DAC off", line);
}

static void test_screen_rows(void)
{
    static const char *const EXPECTED[AKA_DIAG_SYSINFO_ROWS] = {
        "FW 1.2.3",           "Dec 27 2026 10:11:12", "SD free 12345 MB",
        "Battery 3.91V 80%",  "ESP32-S3 rev 0.2",     "PSRAM 16M fl 32M",
        "Up 1h 02m 05s",      "Codec FLAC 24/96",     "DAC 96000/24 -30dB",
    };
    char row[AKA_DIAG_ROW_BYTES];
    for (int i = 0; i < AKA_DIAG_SYSINFO_ROWS; i++) {
        TEST_ASSERT_TRUE(aka_diag_sysinfo_row(&INFO, i, row, sizeof(row)));
        TEST_ASSERT_EQUAL_STRING(EXPECTED[i], row);
    }
    TEST_ASSERT_FALSE(aka_diag_sysinfo_row(&INFO, AKA_DIAG_SYSINFO_ROWS, row, sizeof(row)));
}

static void test_rows_are_cut_to_the_display(void)
{
    aka_diag_sysinfo_t info = INFO;
    snprintf(info.fw, sizeof(info.fw), "v0.1-123-g343c78f-dirty");
    char row[AKA_DIAG_ROW_BYTES];
    aka_diag_sysinfo_row(&info, 0, row, sizeof(row));
    TEST_ASSERT_EQUAL_size_t(20, strlen(row));
}

static aka_diag_record_t record(uint32_t uptime_s, const char *fw)
{
    aka_diag_record_t made = {.magic = AKA_DIAG_RECORD_MAGIC, .uptime_s = uptime_s};
    snprintf(made.fw, sizeof(made.fw), "%s", fw);
    return made;
}

static void test_records_over_resets(void)
{
    const aka_diag_record_t now = record(0, "new");
    aka_diag_records_t before = {.current = record(500, "old")};

    // Right after a crash the run that ended is the one that left the dump.
    aka_diag_records_t next = aka_diag_records_boot(before, true, true, &now);
    TEST_ASSERT_EQUAL_UINT32(500, next.crashed.uptime_s);
    TEST_ASSERT_EQUAL_STRING("new", next.current.fw);

    // Without a card it waits, over later restarts too.
    next.current.uptime_s = 40;
    next = aka_diag_records_boot(next, true, false, &now);
    TEST_ASSERT_EQUAL_UINT32(500, next.crashed.uptime_s);

    // Once the dump is written and erased there is nothing to keep.
    next = aka_diag_records_boot(next, false, false, &now);
    TEST_ASSERT_EQUAL_UINT32(0, next.crashed.magic);
}

static void test_records_after_a_power_cut_are_empty(void)
{
    const aka_diag_record_t now = record(0, "new");
    const aka_diag_records_t noise = {.current = {.magic = 0x12345678, .uptime_s = 9},
                                      .crashed = {.magic = 0xFFFFFFFF}};
    const aka_diag_records_t next = aka_diag_records_boot(noise, true, true, &now);
    TEST_ASSERT_EQUAL_UINT32(0, next.crashed.magic);
}

static void test_the_silent_task_is_named(void)
{
    aka_diag_beat_t beats[] = {
        {.name = "audio_feed", .watched = false, .beat_ms = 0},
        {.name = "player", .watched = true, .beat_ms = 19990},
        {.name = "ui", .watched = true, .beat_ms = 10500},
    };
    TEST_ASSERT_EQUAL_STRING("ui", aka_diag_wdt_culprit(beats, 3, 20000, 10000));
    beats[1].beat_ms = 9000;
    TEST_ASSERT_EQUAL_STRING("player", aka_diag_wdt_culprit(beats, 3, 20000, 10000));
}

// The watchdog also fires for an idle task that is kept off its core.
static void test_no_task_of_ours_is_silent(void)
{
    const aka_diag_beat_t beats[] = {
        {.name = "audio_feed", .watched = false, .beat_ms = 0},
        {.name = "player", .watched = true, .beat_ms = 15000},
        {.name = "ui", .watched = true, .beat_ms = 19500},
    };
    TEST_ASSERT_NULL(aka_diag_wdt_culprit(beats, 3, 20000, 10000));
}

static void test_a_running_task_comes_before_the_ones_it_starves(void)
{
    // The feed spins on its core; the player, silent for longer, cannot run.
    const aka_diag_beat_t beats[] = {
        {.name = "audio_feed", .watched = true, .running = true, .beat_ms = 9500},
        {.name = "player", .watched = true, .beat_ms = 9000},
        {.name = "ui", .watched = true, .running = true, .beat_ms = 19900},
    };
    TEST_ASSERT_EQUAL_STRING("audio_feed", aka_diag_wdt_culprit(beats, 3, 20000, 10000));
}

static aka_diag_crash_t crash_of_the_interrupt(void)
{
    return (aka_diag_crash_t){.reason = "wdt: task=ui",
                              .task = "IDLE0",
                              .pc = 0x1111,
                              .has_vaddr = true,
                              .backtrace = {0x1111, 0x2222},
                              .depth = 2,
                              .corrupted = true};
}

static void test_a_stalled_task_replaces_the_interrupted_one(void)
{
    aka_diag_crash_t crash = crash_of_the_interrupt();
    const aka_diag_stall_t stall = {.task = "ui", .depth = 1, .backtrace = {0x3333}};
    aka_diag_crash_apply_stall(&crash, &stall);
    TEST_ASSERT_EQUAL_STRING("wdt: task=ui", crash.reason);
    TEST_ASSERT_EQUAL_STRING("ui", crash.task);
    TEST_ASSERT_EQUAL_UINT32(0x3333, crash.pc);
    TEST_ASSERT_EQUAL_UINT32(1, crash.depth);
    TEST_ASSERT_EQUAL_UINT32(0x3333, crash.backtrace[0]);
    TEST_ASSERT_FALSE(crash.has_vaddr);
    TEST_ASSERT_FALSE(crash.corrupted);
}

static void test_a_task_that_crashed_itself_keeps_the_dumps_backtrace(void)
{
    aka_diag_crash_t crash = crash_of_the_interrupt();
    const aka_diag_stall_t stall = {.task = "audio_feed", .in_dump = true};
    aka_diag_crash_apply_stall(&crash, &stall);
    TEST_ASSERT_EQUAL_STRING("wdt: task=audio_feed", crash.reason);
    TEST_ASSERT_EQUAL_UINT32(0x1111, crash.pc);
    TEST_ASSERT_EQUAL_UINT32(2, crash.depth);
}

static void test_no_stall_changes_nothing_and_noise_is_bounded(void)
{
    aka_diag_crash_t crash = crash_of_the_interrupt();
    const aka_diag_stall_t none = {0};
    aka_diag_crash_apply_stall(&crash, &none);
    TEST_ASSERT_EQUAL_STRING("IDLE0", crash.task);

    aka_diag_stall_t noise = {.depth = 1000};
    memset(noise.task, 'x', sizeof(noise.task)); // no terminator
    aka_diag_crash_apply_stall(&crash, &noise);
    TEST_ASSERT_EQUAL_size_t(AKA_DIAG_TASK_BYTES, strlen(crash.task));
    TEST_ASSERT_EQUAL_UINT32(AKA_DIAG_BT_MAX, crash.depth);
}

// The screen reads every second: that must not keep the watchdog from firing.
static void test_only_a_cards_first_reading_lengthens_the_watchdog(void)
{
    TEST_ASSERT_EQUAL_INT32(5120, aka_diag_free_space_mb());
    TEST_ASSERT_TRUE(card.read_while_long);
    TEST_ASSERT_FALSE(card.long_now);
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT_EQUAL_INT32(5120, aka_diag_free_space_mb());
        TEST_ASSERT_FALSE(card.read_while_long);
    }
    TEST_ASSERT_EQUAL_INT(1, card.lengthened);
    aka_diag_free_space_new_card();
    (void)aka_diag_free_space_mb();
    TEST_ASSERT_EQUAL_INT(2, card.lengthened);
}

// Every try on such a card can be a long one, so there are only a few.
static void test_a_card_that_cannot_be_measured_is_left_alone(void)
{
    card.result = ESP_FAIL;
    for (int i = 0; i < 10; i++) {
        TEST_ASSERT_EQUAL_INT32(AKA_DIAG_UNKNOWN, aka_diag_free_space_mb());
    }
    TEST_ASSERT_EQUAL_INT(3, card.reads);
    TEST_ASSERT_EQUAL_INT(3, card.lengthened);
    TEST_ASSERT_FALSE(card.long_now);
    aka_diag_free_space_new_card();
    card.result = ESP_OK;
    TEST_ASSERT_EQUAL_INT32(5120, aka_diag_free_space_mb());
}

static void test_a_reading_that_failed_once_is_tried_again(void)
{
    card.result = ESP_FAIL;
    TEST_ASSERT_EQUAL_INT32(AKA_DIAG_UNKNOWN, aka_diag_free_space_mb());
    card.result = ESP_OK;
    TEST_ASSERT_EQUAL_INT32(5120, aka_diag_free_space_mb());
    TEST_ASSERT_TRUE(card.read_while_long);
    TEST_ASSERT_EQUAL_INT32(5120, aka_diag_free_space_mb());
    TEST_ASSERT_FALSE(card.read_while_long);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_console_lines);
    RUN_TEST(test_missing_values);
    RUN_TEST(test_screen_rows);
    RUN_TEST(test_rows_are_cut_to_the_display);
    RUN_TEST(test_records_over_resets);
    RUN_TEST(test_records_after_a_power_cut_are_empty);
    RUN_TEST(test_the_silent_task_is_named);
    RUN_TEST(test_no_task_of_ours_is_silent);
    RUN_TEST(test_a_running_task_comes_before_the_ones_it_starves);
    RUN_TEST(test_a_stalled_task_replaces_the_interrupted_one);
    RUN_TEST(test_a_task_that_crashed_itself_keeps_the_dumps_backtrace);
    RUN_TEST(test_no_stall_changes_nothing_and_noise_is_bounded);
    RUN_TEST(test_only_a_cards_first_reading_lengthens_the_watchdog);
    RUN_TEST(test_a_card_that_cannot_be_measured_is_left_alone);
    RUN_TEST(test_a_reading_that_failed_once_is_tried_again);
    return UNITY_END();
}
