// The type and the looks' kit against pictures of the mock-up (tests/golden/
// look/, made by make.sh there), the settings that steer it and odd input.
#include <string.h>

#include "aka_look_priv.h"
#include "fake_ui.h"
#include "unity.h"

#define ALLOWED 40 // of the 4032 pixels
#define COUNT(array) ((int)(sizeof(array) / sizeof((array)[0])))

static void (*scene)(void);

static void draw(void)
{
    scene();
}

static const aka_screen_ops_t KIT_OPS = {.draw = draw};
AKA_SCREEN(kit, KIT_OPS);
static const aka_screen_ops_t OTHER_OPS = {.draw = draw};
AKA_SCREEN(other, OTHER_OPS);

static void show(void (*what)(void))
{
    scene = what;
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("kit"));
    aka_ui_redraw();
    fake_ui_pump();
}

// The same scene from the start, as a screen that was just opened.
static void reopen(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("home"));
    fake_ui_pump();
    show(scene);
}

void setUp(void)
{
    aka_look_set(AKA_LOOK_CASSETTE);
    aka_look_motion_set(AKA_MOTION_AUTO);
    aka_ui_backlight_set(true);
    aka_ui_lock_set(false);
    fake_ui_start();
}

void tearDown(void) {}

// ---------------- type ----------------

static const char *sample;

static void type_scene(void)
{
    aka_type_mini(sample, 2, 3, AKA_INK_DARK);
    aka_type_bold(sample, 2, 13, AKA_INK_DARK);
    aka_type_stretch(sample, 2, 25, 80, 21, AKA_INK_DARK, NULL);
}

static void test_type_matches_the_mock_up(void)
{
    static const struct {
        const char *text;
        const char *picture;
    } SAMPLES[] = {
        {"Teardrop", "look/type_teardrop.txt"},
        {"Группа крови", "look/type_cyrillic.txt"},
        {"Jóga", "look/type_joga.txt"},
        {"日本", "look/type_boxes.txt"},
    };
    for (int i = 0; i < COUNT(SAMPLES); i++) {
        sample = SAMPLES[i].text;
        show(type_scene);
        fake_ui_assert_close(SAMPLES[i].picture, ALLOWED);
    }
}

static void test_a_mark_written_on_its_own_joins_its_letter(void)
{
    TEST_ASSERT_EQUAL(aka_type_bold_width("Jóga"), aka_type_bold_width("Jo\xCC\x81ga"));
    sample = "Jo\xCC\x81ga";
    show(type_scene);
    fake_ui_assert_close("look/type_joga.txt", ALLOWED);
}

static void test_widths(void)
{
    TEST_ASSERT_EQUAL(0, aka_type_bold_width(""));
    TEST_ASSERT_EQUAL(0, aka_type_mini_width(""));
    TEST_ASSERT_EQUAL(5, aka_type_bold_width("a"));
    TEST_ASSERT_EQUAL(11, aka_type_bold_width("日本")); // two boxes
    TEST_ASSERT_EQUAL(7, aka_type_mini_width("日本"));
    TEST_ASSERT_EQUAL(aka_type_bold_width("..."), aka_type_bold_width("…"));
    TEST_ASSERT_EQUAL(aka_type_mini_width("\xEF\xBF\xBD"), aka_type_mini_width("\xFF"));
}

static void clip_scene(void)
{
    const aka_area_t before = aka_type_clip((aka_area_t){10, 10, 5, 4});
    aka_type_rect(0, 0, 84, 48, AKA_INK_DARK);
    aka_type_disc(12, 12, 40, AKA_INK_DARK);
    aka_type_stretch("W", 0, 0, 80, 40, AKA_INK_DARK, NULL);
    (void)aka_type_clip(before);
}

static void test_nothing_is_drawn_outside_the_clip_area(void)
{
    show(clip_scene);
    TEST_ASSERT_EQUAL(20, fake_ui_pixels(0, 0, 84, 48));
    TEST_ASSERT_EQUAL(20, fake_ui_pixels(10, 10, 15, 14));
}

static void far_scene(void)
{
    aka_type_rect(-2000000000, -2000000000, 2000000000, 2000000000, AKA_INK_DARK);
    aka_type_line(-1e9f, 5, 1e9f, 5, AKA_INK_DARK);
    aka_type_box(2000000000, 0, 2000000000, 10, AKA_INK_DARK);
    aka_type_mini("far", 2000000000, -2000000000, AKA_INK_DARK);
    aka_type_stretch("far", -50, -50, 2000000000, 2000000000, AKA_INK_FLIP, NULL);
}

static void test_coordinates_far_off_the_screen_are_harmless(void)
{
    show(far_scene);
    TEST_ASSERT_TRUE(fake_ui_pixels(0, 0, 84, 48) >= 0);
}

// ---------------- the kit in both looks ----------------

static aka_look_row_t library_row(int index, void *ctx)
{
    static const aka_look_row_t ROWS[] = {
        {"Teardrop", "5:30"},     {"So What", "9:22"}, {"Paranoid Android", "6:27"},
        {"Группа крови", "4:45"}, {"Jóga", "5:05"},    {"Shine On You Crazy Diamond", "13:31"},
        {"Hoppípolla", "4:28"},   {"Aja", "8:00"},
    };
    (void)ctx;
    return ROWS[index];
}

static void library_scene(void)
{
    aka_look_rows(&(aka_look_list_t){.count = 8, .selected = 2, .row = library_row});
}

static aka_look_row_t settings_row(int index, void *ctx)
{
    static const aka_look_row_t ROWS[] = {
        {"Look", "Cassette"},  {"EQ", "Warm"},       {"Gain", "High"},
        {"ReplayGain", "Off"}, {"Backlight", "70%"}, {"Contrast", "60"},
        {"Auto-off", "Never"}, {"Resume", "On"},     {"Gapless", "On"},
    };
    (void)ctx;
    if (index == 0 && aka_look() == AKA_LOOK_LOUD) {
        return (aka_look_row_t){"Look", "Loud type"};
    }
    return ROWS[index];
}

static void settings_scene(void)
{
    aka_look_rows(
        &(aka_look_list_t){.count = 9, .selected = 0, .row = settings_row, .values = true});
}

static void nocard_scene(void)
{
    aka_look_notice(AKA_LOOK_ICON_SOURCES, "No card", "E01 Put an SD card in");
}

static void confirm_scene(void)
{
    aka_look_confirm("Delete it?", "Road trip.m3u8");
}

static void search_scene(void)
{
    aka_look_picker("JO", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", 6);
}

static void sleep_scene(void)
{
    aka_look_progress("Sleep", "18 min left", 40);
}

static int menu_at;

static void menu_scene(void)
{
    static aka_menu_item_t items[] = {
        {.title = "Library", .screen = "library"},     {.title = "Queue", .screen = "queue"},
        {.title = "Radio", .screen = "stations"},      {.title = "Sources", .screen = "sources"},
        {.title = "Bluetooth", .screen = "bluetooth"}, {.title = "Lyrics", .screen = "lyrics"},
        {.title = "Visualizer", .screen = "spectrum"}, {.title = "Alarm", .screen = "alarm"},
        {.title = "Sleep", .screen = "sleeptimer"},    {.title = "Wi-Fi", .screen = "wifi"},
        {.title = "USB", .screen = "usbshare"},        {.title = "Search", .screen = "search"},
        {.title = "Settings", .screen = "settings"},   {.title = "Update", .screen = "update"},
        {.title = "System info", .screen = "sysinfo"},
    };
    static const aka_menu_item_t *entries[COUNT(items)];
    for (int i = 0; i < COUNT(items); i++) {
        entries[i] = &items[i];
    }
    aka_look_menu(COUNT(items), menu_at, entries);
}

static void toast_scene(void)
{
    aka_look_toast("Locked");
}

static const struct {
    void (*scene)(void);
    const char *name;
} PICTURES[] = {
    {library_scene, "library"}, {settings_scene, "settings"}, {nocard_scene, "nocard"},
    {confirm_scene, "confirm"}, {search_scene, "search"},     {sleep_scene, "sleep"},
    {menu_scene, "menu"},       {toast_scene, "toast"},
};

static void assert_look(aka_look_t look, const char *prefix)
{
    menu_at = 0;
    aka_look_set(look);
    for (int i = 0; i < COUNT(PICTURES); i++) {
        char name[64];
        snprintf(name, sizeof(name), "look/%s_%s.txt", prefix, PICTURES[i].name);
        scene = PICTURES[i].scene;
        reopen();
        fake_ui_assert_close(name, ALLOWED);
    }
}

static void test_cassette_matches_the_mock_up(void)
{
    assert_look(AKA_LOOK_CASSETTE, "tape");
}

static void test_loud_type_matches_the_mock_up(void)
{
    assert_look(AKA_LOOK_LOUD, "type");
}

// ---------------- what steers it ----------------

static void test_the_look_setting_of_no_look_is_cassette(void)
{
    aka_look_set(AKA_LOOK_LOUD);
    TEST_ASSERT_EQUAL(AKA_LOOK_LOUD, aka_look());
    aka_look_set((aka_look_t)7);
    TEST_ASSERT_EQUAL(AKA_LOOK_CASSETTE, aka_look());
}

static void test_may_move_follows_the_setting_and_the_backlight(void)
{
    static const struct {
        aka_motion_t motion;
        bool lit;
        bool dark;
    } CASES[] = {
        {AKA_MOTION_AUTO, true, false},
        {AKA_MOTION_ON, true, true},
        {AKA_MOTION_OFF, false, false},
        {(aka_motion_t)7, true, false},
    };
    for (int i = 0; i < COUNT(CASES); i++) {
        aka_look_motion_set(CASES[i].motion);
        aka_ui_backlight_set(true);
        TEST_ASSERT_EQUAL(CASES[i].lit, aka_ui_may_move());
        aka_ui_backlight_set(false);
        TEST_ASSERT_EQUAL(CASES[i].dark, aka_ui_may_move());
    }
}

static void test_the_lock_is_told(void)
{
    TEST_ASSERT_FALSE(aka_ui_locked());
    aka_ui_lock_set(true);
    TEST_ASSERT_TRUE(aka_ui_locked());
    aka_ui_lock_set(false);
    TEST_ASSERT_FALSE(aka_ui_locked());
}

// ---------------- motion ----------------

static void snapshot(char dump[FAKE_DUMP_BYTES])
{
    fake_ui_dump(dump);
}

static int moving_at;

static void moving_scene(void)
{
    aka_look_rows(&(aka_look_list_t){.count = 8, .selected = moving_at, .row = library_row});
}

// The picture right after the selection moved, and once it has settled.
static void move_selection(char first[FAKE_DUMP_BYTES], char settled[FAKE_DUMP_BYTES])
{
    moving_at = 2;
    scene = moving_scene;
    reopen();
    moving_at = 3;
    aka_ui_redraw();
    fake_ui_pump();
    snapshot(first);
    fake_ui_advance(800);
    snapshot(settled);
}

static void test_rows_slide_only_if_they_may_move(void)
{
    static char first[FAKE_DUMP_BYTES];
    static char settled[FAKE_DUMP_BYTES];
    for (int look = AKA_LOOK_CASSETTE; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        aka_look_motion_set(AKA_MOTION_ON);
        move_selection(first, settled);
        TEST_ASSERT_TRUE(strcmp(first, settled) != 0);

        aka_look_motion_set(AKA_MOTION_OFF);
        move_selection(first, settled);
        TEST_ASSERT_EQUAL_STRING(settled, first);
    }
}

static void test_the_menu_slides_the_short_way_round_and_settles(void)
{
    static char first[FAKE_DUMP_BYTES];
    static char wanted[FAKE_DUMP_BYTES];
    menu_at = 0;
    scene = menu_scene;
    reopen();
    menu_at = 14; // one step back from the first entry
    aka_ui_redraw();
    fake_ui_pump();
    snapshot(first);
    fake_ui_advance(800);
    snapshot(wanted);
    TEST_ASSERT_TRUE(strcmp(first, wanted) != 0);
    reopen(); // as it is without a slide
    snapshot(first);
    TEST_ASSERT_EQUAL_STRING(wanted, first);
}

static void edit_scene(void)
{
    aka_look_rows(&(aka_look_list_t){
        .count = 9, .selected = 0, .row = settings_row, .values = true, .editing = true});
}

static void test_a_value_that_is_edited_blinks(void)
{
    static char shown[FAKE_DUMP_BYTES];
    static char later[FAKE_DUMP_BYTES];
    scene = edit_scene;
    reopen();
    snapshot(shown);
    fake_ui_advance(900);
    snapshot(later);
    TEST_ASSERT_TRUE(strcmp(shown, later) != 0);
    fake_ui_advance(300); // 1.2 s after the start
    snapshot(later);
    TEST_ASSERT_EQUAL_STRING(shown, later);
}

// ---------------- odd input ----------------

#define LONG_LABEL "abcdefghij abcdefghij abcdefghij abcdefghij abcdefghij abcde"

static const char *long_label;

static aka_look_row_t long_row(int index, void *ctx)
{
    (void)index;
    (void)ctx;
    return (aka_look_row_t){long_label, "70%"};
}

static void long_scene(void)
{
    aka_look_rows(&(aka_look_list_t){.count = 1, .row = long_row, .values = true});
}

static void test_a_long_label_scrolls_and_leaves_the_value_alone(void)
{
    static char first[FAKE_DUMP_BYTES];
    static char later[FAKE_DUMP_BYTES];
    TEST_ASSERT_EQUAL(60, strlen(LONG_LABEL));
    long_label = LONG_LABEL;
    for (int look = AKA_LOOK_CASSETTE; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        scene = long_scene;
        reopen();
        snapshot(first);
        fake_ui_advance(3000);
        snapshot(later);
        TEST_ASSERT_TRUE(strcmp(first, later) != 0); // it scrolls
        // The value: at the right in Cassette, large below in Loud type.
        const int top = look == AKA_LOOK_LOUD ? 20 : 25;
        const int left = look == AKA_LOOK_LOUD ? 0 : 66;
        for (int y = top; y < (look == AKA_LOOK_LOUD ? 34 : 30); y++) {
            const size_t at = (size_t)y * (AKA_LCD_WIDTH + 1) + (size_t)left;
            TEST_ASSERT_EQUAL_STRING_LEN(first + at, later + at, 78 - left);
        }
    }
}

static void empty_scene(void)
{
    aka_look_rows(&(aka_look_list_t){.count = 0, .row = library_row});
}

static void empty_notice_scene(void)
{
    aka_look_notice(AKA_LOOK_ICON_INFO, "Empty", "Nothing here");
}

static void test_an_empty_list_shows_a_notice(void)
{
    static char list[FAKE_DUMP_BYTES];
    static char notice[FAKE_DUMP_BYTES];
    for (int look = AKA_LOOK_CASSETTE; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        scene = empty_scene;
        reopen();
        snapshot(list);
        scene = empty_notice_scene;
        reopen();
        snapshot(notice);
        TEST_ASSERT_EQUAL_STRING(notice, list);
        TEST_ASSERT_TRUE(fake_ui_pixels(0, 0, 84, 48) > 0);
    }
}

static void odd_scene(void)
{
    aka_look_rows(&(aka_look_list_t){.count = 3, .selected = 99, .row = library_row});
    aka_look_rows(NULL);
    aka_look_notice(AKA_LOOK_ICON_COUNT, NULL, NULL);
    aka_look_confirm(NULL, NULL);
    aka_look_progress(NULL, NULL, -5);
    aka_look_progress("a title far too long for the label of the cassette", "and its hint", 500);
    aka_look_picker(NULL, "", -1);
    aka_look_picker("a text that is much too long for the box of the picker", "ÄÖ", -7);
    aka_look_toast(NULL);
    aka_look_poster(0, 0, 84, 48, "");
    aka_look_poster(0, 0, 84, 48, "   ");
    aka_look_poster(0, 0, 84, 48,
                    "a b c d e f g h i j k l m n o p q r s t u v w x y z a b c d e f g h i j");
    aka_look_menu(0, 0, NULL);
}

static void test_missing_and_oversized_input_is_harmless(void)
{
    for (int look = AKA_LOOK_CASSETTE; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        scene = odd_scene;
        reopen();
        fake_ui_advance(5000);
    }
}

static void test_a_long_toast_stays_until_it_has_scrolled(void)
{
    TEST_ASSERT_EQUAL(AKA_UI_TOAST_MS, aka_look_toast_ms("Locked"));
    const char *text = "LOW BATTERY, VOLUME MAX 80%";
    const int over = aka_type_bold_width(text) - 72;
    TEST_ASSERT_EQUAL(2 * AKA_UI_MARQUEE_PAUSE_MS + over * AKA_UI_MARQUEE_STEP_MS,
                      aka_look_toast_ms(text));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_type_matches_the_mock_up);
    RUN_TEST(test_a_mark_written_on_its_own_joins_its_letter);
    RUN_TEST(test_widths);
    RUN_TEST(test_nothing_is_drawn_outside_the_clip_area);
    RUN_TEST(test_coordinates_far_off_the_screen_are_harmless);
    RUN_TEST(test_cassette_matches_the_mock_up);
    RUN_TEST(test_loud_type_matches_the_mock_up);
    RUN_TEST(test_the_look_setting_of_no_look_is_cassette);
    RUN_TEST(test_may_move_follows_the_setting_and_the_backlight);
    RUN_TEST(test_the_lock_is_told);
    RUN_TEST(test_rows_slide_only_if_they_may_move);
    RUN_TEST(test_the_menu_slides_the_short_way_round_and_settles);
    RUN_TEST(test_a_value_that_is_edited_blinks);
    RUN_TEST(test_a_long_label_scrolls_and_leaves_the_value_alone);
    RUN_TEST(test_an_empty_list_shows_a_notice);
    RUN_TEST(test_missing_and_oversized_input_is_harmless);
    RUN_TEST(test_a_long_toast_stays_until_it_has_scrolled);
    return UNITY_END();
}
