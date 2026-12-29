// What the spoken and chapters screens show and do with the keys.
#include <stdio.h>
#include <string.h>

#include "aka_lcd.h"
#include "aka_look.h"
#include "aka_spoken.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "unity.h"

static char drawn[512]; // the notice and rows of the frame, one per line
static const aka_screen_ops_t *files;
static const aka_screen_ops_t *chapters;
static struct {
    size_t items, chapter_count;
    bool active;
    float speed;
    int skipped, stepped, went, played;
    char pushed[16];
} fake;

// ---------------- the fakes ----------------

void aka_screen_register(aka_screen_t *screen)
{
    *(strcmp(screen->name, "spoken") == 0 ? &files : &chapters) = screen->ops;
}

void aka_menu_item_register(aka_menu_item_t *item)
{
    (void)item;
}

static void note(const char *text)
{
    const size_t n = strlen(drawn);
    snprintf(drawn + n, sizeof(drawn) - n, "%s\n", text);
}

// The looks' kit: a row is "label|value", the chosen one with "> " before it.
void aka_look_rows(const aka_look_list_t *list)
{
    for (int i = 0; i < list->count; i++) {
        const aka_look_row_t row = list->row(i, list->ctx);
        char text[128];
        snprintf(text, sizeof(text), "%s%s|%s", i == list->selected ? "> " : "  ", row.label,
                 row.value != NULL ? row.value : "");
        note(text);
    }
}

void aka_look_notice(aka_look_icon_t icon, const char *title, const char *text)
{
    TEST_ASSERT_EQUAL(AKA_LOOK_ICON_SPOKEN, icon);
    note(title);
    note(text);
}

void aka_lcd_text(int x, int y, aka_lcd_font_t font, const char *text)
{
    (void)x;
    (void)y;
    (void)font;
    (void)text;
}

void aka_lcd_invert_rect(int x, int y, int width, int height)
{
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}

void aka_lcd_rect(int x, int y, int width, int height, aka_lcd_fill_t fill, bool on)
{
    (void)x;
    (void)y;
    (void)width;
    (void)height;
    (void)fill;
    (void)on;
}

// What the list widget needs to draw, which these screens do themselves.
int aka_ui_cell_width(aka_lcd_font_t font)
{
    (void)font;
    return 4;
}

int aka_ui_cell_height(aka_lcd_font_t font)
{
    (void)font;
    return 6;
}

void aka_ui_text_box(int x, int y, int width, aka_lcd_font_t font, const char *text, int skip)
{
    (void)x;
    (void)y;
    (void)width;
    (void)font;
    (void)text;
    (void)skip;
}

esp_err_t aka_ui_toast(const char *text)
{
    note(text);
    return ESP_OK;
}

esp_err_t aka_ui_push(const char *name)
{
    snprintf(fake.pushed, sizeof(fake.pushed), "%s", name);
    return ESP_OK;
}

void aka_ui_redraw(void) {}
void aka_spoken_on_change(void (*fn)(void))
{
    (void)fn;
}
void aka_spoken_scan(void) {}
bool aka_spoken_scanning(void)
{
    return false;
}
size_t aka_spoken_items(void)
{
    return fake.items;
}

bool aka_spoken_item(size_t index, aka_spoken_item_t *out)
{
    *out = (aka_spoken_item_t){.cells = 3, .is_new = index == 1};
    snprintf(out->name, sizeof(out->name), "%s",
             index == 0 ? "a very long title of a book" : "test");
    return index < fake.items;
}

void aka_spoken_bar(const aka_spoken_item_t *item, char *out, size_t size)
{
    snprintf(out, size, "%s", item->is_new ? "new" : "[###---]");
}

esp_err_t aka_spoken_play(size_t index)
{
    fake.played = (int)index + 1;
    return ESP_OK;
}

bool aka_spoken_active(void)
{
    return fake.active;
}
float aka_spoken_speed(void)
{
    return fake.speed;
}
float aka_spoken_next_speed(void)
{
    return 1.25f;
}

esp_err_t aka_spoken_set_speed(float speed)
{
    fake.speed = speed;
    return ESP_OK;
}

esp_err_t aka_spoken_skip(int seconds)
{
    fake.skipped = seconds;
    return ESP_OK;
}

esp_err_t aka_spoken_chapter_step(int step)
{
    fake.stepped = step;
    return ESP_OK;
}

esp_err_t aka_spoken_chapter_go(size_t index)
{
    fake.went = (int)index + 1;
    return ESP_OK;
}

size_t aka_spoken_chapters(void)
{
    return fake.chapter_count;
}
int aka_spoken_chapter_now(void)
{
    return 1;
}

bool aka_spoken_chapter_get(size_t index, aka_spoken_chapter_t *out)
{
    out->start_ms = (uint32_t)index * 65000;
    snprintf(out->title, sizeof(out->title), "Part %u", (unsigned)index + 1);
    return index < fake.chapter_count;
}

// ---------------- the tests ----------------

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.speed = 1.0f;
    drawn[0] = '\0';
}

void tearDown(void) {}

static void draw(const aka_screen_ops_t *screen)
{
    drawn[0] = '\0';
    screen->draw();
}

static void key(const aka_screen_ops_t *screen, aka_key_id_t id, aka_key_action_t action)
{
    const aka_event_key_t event = {.key = id, .action = action, .value = 1};
    screen->on_event(&event);
}

static void test_each_file_has_its_bar_or_new(void)
{
    fake.items = 2;
    draw(files);
    TEST_ASSERT_EQUAL_STRING("> a very long title of a book|###---\n  test|new\n", drawn);
}

static void test_an_empty_list_says_so(void)
{
    draw(files);
    TEST_ASSERT_EQUAL_STRING("Spoken\nNo spoken files\n", drawn);
    key(files, AKA_KEY_ENC, AKA_KEY_PUSH);
    TEST_ASSERT_EQUAL_INT(0, fake.played);
}

static void test_a_push_plays_and_shows_the_chapters(void)
{
    fake.items = 2;
    draw(files);
    key(files, AKA_KEY_ENC, AKA_KEY_ROTATE);
    key(files, AKA_KEY_ENC, AKA_KEY_PUSH);
    TEST_ASSERT_EQUAL_INT(2, fake.played);
    TEST_ASSERT_EQUAL_STRING("chapters", fake.pushed);
}

static void test_the_chapters_with_the_one_that_plays(void)
{
    fake.active = true;
    fake.chapter_count = 3;
    chapters->on_enter();
    draw(chapters);
    TEST_ASSERT_NOT_NULL(strstr(drawn, "  0:00 Part 1|\n"));
    TEST_ASSERT_NOT_NULL(strstr(drawn, "> 1:05 Part 2|NOW\n"));
    TEST_ASSERT_NOT_NULL(strstr(drawn, "Speed 1x")); // the speed, as a message
    key(chapters, AKA_KEY_ENC, AKA_KEY_ROTATE);
    key(chapters, AKA_KEY_ENC, AKA_KEY_PUSH);
    TEST_ASSERT_EQUAL_INT(3, fake.went);
}

static void test_the_chapters_of_nothing_say_so(void)
{
    chapters->on_enter();
    draw(chapters);
    TEST_ASSERT_EQUAL_STRING("Chapters\nNo spoken file is playing\n", drawn);
}

static void test_short_keys_skip_and_long_ones_step(void)
{
    fake.active = true;
    chapters->on_enter();
    draw(chapters);
    TEST_ASSERT_NOT_NULL(strstr(drawn, "Chapters\nNo chapters. Prev -15s  Next +30s\n"));
    key(chapters, AKA_KEY_MX2, AKA_KEY_PRESS);
    key(chapters, AKA_KEY_MX2, AKA_KEY_RELEASE);
    TEST_ASSERT_EQUAL_INT(-15, fake.skipped);
    key(chapters, AKA_KEY_MX3, AKA_KEY_PRESS);
    key(chapters, AKA_KEY_MX3, AKA_KEY_RELEASE);
    TEST_ASSERT_EQUAL_INT(30, fake.skipped);
    fake.skipped = 0;
    key(chapters, AKA_KEY_MX3, AKA_KEY_PRESS);
    key(chapters, AKA_KEY_MX3, AKA_KEY_LONG);
    key(chapters, AKA_KEY_MX3, AKA_KEY_RELEASE);
    TEST_ASSERT_EQUAL_INT(1, fake.stepped);
    TEST_ASSERT_EQUAL_INT(0, fake.skipped);
}

static void test_a_long_push_sets_the_next_speed(void)
{
    key(files, AKA_KEY_ENC, AKA_KEY_LONG);
    TEST_ASSERT_EQUAL_FLOAT(1.25f, fake.speed);
    TEST_ASSERT_NOT_NULL(strstr(drawn, "Speed 1.25x"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_each_file_has_its_bar_or_new);
    RUN_TEST(test_an_empty_list_says_so);
    RUN_TEST(test_a_push_plays_and_shows_the_chapters);
    RUN_TEST(test_the_chapters_with_the_one_that_plays);
    RUN_TEST(test_the_chapters_of_nothing_say_so);
    RUN_TEST(test_short_keys_skip_and_long_ones_step);
    RUN_TEST(test_a_long_push_sets_the_next_speed);
    return UNITY_END();
}
