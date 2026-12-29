// The looks' kit: text in its place, posters and the screens that are not
// lists, drawn as design/lcd/looks.js draws them. UI task only. Plain C, tested
// on the host.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "aka_look_priv.h"
#include "aka_ui_priv.h"

#define SCREEN_WIDTH AKA_LCD_WIDTH
#define SCREEN_HEIGHT AKA_LCD_HEIGHT
#define SCROLLS_MAX 8 // texts that scroll on one screen
#define TOAST_BOX_CASSETTE 72
#define TOAST_BOX_LOUD 80
#define TOAST_WIDTH_MAX 80
#define LINE_BYTES 192
#define LINES_MAX 3
#define WORDS_MAX 32
#define PI_F 3.14159265f

typedef struct {
    uint32_t text; // hash of what scrolls there
    uint32_t start_ms;
} scroll_t;

static struct {
    scroll_t scrolls[SCROLLS_MAX];
    int scrolled; // of this frame
    uint32_t shown_ms; // when the screen was shown
} kit;

void aka_look_frame_begin(void)
{
    // What did not scroll in the last frame starts over when it comes back.
    for (int i = kit.scrolled; i < SCROLLS_MAX; i++) {
        kit.scrolls[i] = (scroll_t){0};
    }
    kit.scrolled = 0;
    aka_type_no_clip();
}

void aka_look_screen_changed(void)
{
    for (int i = 0; i < SCROLLS_MAX; i++) {
        kit.scrolls[i] = (scroll_t){0};
    }
    kit.scrolled = 0;
    kit.shown_ms = aka_ui_now_ms();
    aka_look_rows_restart();
}

// FNV-1a; never 0, which marks a free place.
static uint32_t hash_of(const char *text, int box)
{
    uint32_t hash = 2166136261u ^ (uint32_t)box;
    for (; *text != '\0'; text++) {
        hash = (hash ^ (uint8_t)*text) * 16777619u;
    }
    return hash | 1u;
}

// The offset of the marquee that started at `start_ms`; asks for the next draw.
static int scrolled_since(uint32_t start_ms, int width, int box)
{
    const aka_marquee_step_t step = aka_marquee_at(width, box, aka_ui_now_ms() - start_ms);
    if (step.next_ms != AKA_UI_NO_DEADLINE) {
        aka_ui_redraw_in(step.next_ms);
    }
    return step.offset;
}

int aka_look_scroll(const char *text, int width, int box)
{
    if (width <= box || box <= 0) {
        return 0;
    }
    const int place = kit.scrolled < SCROLLS_MAX ? kit.scrolled++ : SCROLLS_MAX - 1;
    const uint32_t hash = hash_of(text, box);
    if (kit.scrolls[place].text != hash) {
        kit.scrolls[place] = (scroll_t){.text = hash, .start_ms = aka_ui_now_ms()};
    }
    return scrolled_since(kit.scrolls[place].start_ms, width, box);
}

// ---------------- text in its place ----------------

// Room above and below the line for the marks, inside the clip area.
#define MINI_CLIP_ABOVE 2
#define MINI_CLIP_HEIGHT 8
#define BOLD_CLIP_ABOVE 3
#define BOLD_CLIP_HEIGHT 12

void aka_look_mini_in(const char *text, int x, int y, int box, aka_ink_t ink)
{
    if (box <= 0) {
        return;
    }
    const aka_area_t before =
        aka_type_clip((aka_area_t){x, y - MINI_CLIP_ABOVE, box, MINI_CLIP_HEIGHT});
    const int offset = aka_look_scroll(text, aka_type_mini_width(text), box);
    aka_type_mini(text, x - offset, y, ink);
    (void)aka_type_clip(before);
}

void aka_look_bold_in(const char *text, int x, int y, int box, aka_ink_t ink)
{
    if (box <= 0) {
        return;
    }
    const aka_area_t before =
        aka_type_clip((aka_area_t){x, y - BOLD_CLIP_ABOVE, box, BOLD_CLIP_HEIGHT});
    const int offset = aka_look_scroll(text, aka_type_bold_width(text), box);
    aka_type_bold(text, x - offset, y, ink);
    (void)aka_type_clip(before);
}

// Halves go to the right, as in the mock-up.
static int middle_of(int x, int box, int width)
{
    return x + (box - width + 1) / 2;
}

void aka_look_mini_centred(const char *text, int x, int y, int box, aka_ink_t ink)
{
    const int width = aka_type_mini_width(text);
    if (width <= box) {
        aka_type_mini(text, middle_of(x, box, width), y, ink);
    } else {
        aka_look_mini_in(text, x, y, box, ink);
    }
}

void aka_look_bold_centred(const char *text, int x, int y, int box, aka_ink_t ink)
{
    const int width = aka_type_bold_width(text);
    if (width <= box) {
        aka_type_bold(text, middle_of(x, box, width), y, ink);
    } else {
        aka_look_bold_in(text, x, y, box, ink);
    }
}

void aka_look_mini_right(const char *text, int right, int y, int box, aka_ink_t ink)
{
    const int width = aka_type_mini_width(text);
    if (width <= box) {
        aka_type_mini(text, right - width, y, ink);
    } else {
        aka_look_mini_in(text, right - box, y, box, ink);
    }
}

void aka_look_fill(aka_ink_t ink)
{
    aka_type_no_clip();
    aka_type_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, ink);
}

// ---------------- posters ----------------

typedef struct {
    int count;
    const char *start[WORDS_MAX];
    int width[WORDS_MAX]; // in bold; -1 for the nothing between two spaces
    int space;            // what one more word on a line adds besides itself
    const char *end;      // of the text
} words_t;

typedef struct {
    int count;
    int first[LINES_MAX + 1]; // the first word of each line, and one past the last
} lines_t;

// Copies the whole characters of [from, to) that fit.
static void copy_part(char out[LINE_BYTES], const char *from, const char *to)
{
    size_t used = 0;
    while (from + used < to) {
        const size_t next = aka_ui_char_bytes(from + used);
        if (used + next >= LINE_BYTES) {
            break;
        }
        used += next;
    }
    memcpy(out, from, used);
    out[used] = '\0';
}

static void split_words(const char *text, words_t *words)
{
    static char word[LINE_BYTES];
    words->count = 0;
    words->space = aka_type_bold_width(" ") + 2;
    const char *start = text;
    for (const char *at = text;; at++) {
        // The last place takes the rest of a text of very many words.
        if (*at == '\0' || (*at == ' ' && words->count < WORDS_MAX - 1)) {
            copy_part(word, start, at);
            words->start[words->count] = start;
            words->width[words->count] = *word != '\0' ? aka_type_bold_width(word) : -1;
            words->count++;
            start = at + 1;
        }
        if (*at == '\0') {
            words->end = at;
            return;
        }
    }
}

static int line_width(const words_t *words, int first, int past)
{
    int width = (past - first - 1) * words->space;
    for (int i = first; i < past; i++) {
        width += words->width[i];
    }
    return width;
}

// Tries every way to put the words from `from` on into the lines from `line` on
// and keeps the one whose widest line is narrowest.
static void balance(const words_t *words, lines_t *trial, int line, int from, int widest,
                    lines_t *best, int *score)
{
    trial->first[line] = from;
    if (line == trial->count - 1) {
        const int last = line_width(words, from, words->count);
        const int most = last > widest ? last : widest;
        if (most < *score) {
            *score = most;
            *best = *trial;
        }
        return;
    }
    const int left = trial->count - line - 1;
    for (int next = from + 1; next <= words->count - left; next++) {
        const int width = line_width(words, from, next);
        balance(words, trial, line + 1, next, width > widest ? width : widest, best, score);
    }
}

#define ONE_LINE_CHARS 9  // a shorter title stays whole
#define TWO_LINE_CHARS 18 // a longer one may take three lines

static lines_t split(const char *text, const words_t *words, int most)
{
    const int chars = aka_ui_chars(text);
    int count = 1;
    if (chars > ONE_LINE_CHARS) {
        count = most > 0 ? most : (chars > TWO_LINE_CHARS ? 3 : 2);
        count = count > LINES_MAX ? LINES_MAX : count;
        count = count > words->count ? words->count : count;
    }
    lines_t trial = {.count = count};
    lines_t best = trial;
    int score = INT32_MAX;
    balance(words, &trial, 0, 0, 0, &best, &score);
    best.first[count] = words->count;
    return best;
}

#define LINE_GAP 2

static void poster_line(const char *line, int x, int y, int width, int height, aka_ink_t ink,
                        bool top)
{
    const aka_stretch_t how = {.top = top};
    const int natural = aka_type_bold_width(line);
    if (natural <= width) {
        aka_type_stretch(line, x, y, width, height, ink, &how);
        return;
    }
    const aka_area_t before = aka_type_clip((aka_area_t){x, y, width, height});
    const int offset = aka_look_scroll(line, natural, width);
    aka_type_stretch(line, x - offset, y, natural, height, ink, &how);
    (void)aka_type_clip(before);
}

void aka_look_poster_ink(const char *text, int x, int y, int width, int height, aka_ink_t ink,
                         int most)
{
    static words_t words;
    static char line[LINE_BYTES];
    if (text == NULL || *text == '\0') {
        return;
    }
    split_words(text, &words);
    const lines_t lines = split(text, &words, most);
    const int high = (height - LINE_GAP * (lines.count - 1)) / lines.count;
    for (int i = 0; i < lines.count; i++) {
        const int past = lines.first[i + 1];
        const char *end = past < words.count ? words.start[past] - 1 : words.end;
        copy_part(line, words.start[lines.first[i]], end);
        poster_line(line, x, y + i * (high + LINE_GAP), width, high, ink,
                    lines.count == 2 && i == 0);
    }
}

void aka_look_poster(int x, int y, int width, int height, const char *text)
{
    aka_look_poster_ink(text, x, y, width, height, AKA_INK_DARK, 0);
}

// ---------------- toast ----------------

static int toast_width(const char *text)
{
    const int width = aka_type_bold_width(text) + 12;
    return width < TOAST_WIDTH_MAX ? width : TOAST_WIDTH_MAX;
}

uint32_t aka_look_toast_ms(const char *text)
{
    const int box = aka_look() == AKA_LOOK_LOUD ? TOAST_BOX_LOUD : TOAST_BOX_CASSETTE;
    const int over = aka_type_bold_width(text) - box;
    if (over <= 0) {
        return AKA_UI_TOAST_MS;
    }
    const uint32_t scroll = 2 * AKA_UI_MARQUEE_PAUSE_MS + (uint32_t)over * AKA_UI_MARQUEE_STEP_MS;
    return scroll > AKA_UI_TOAST_MS ? scroll : AKA_UI_TOAST_MS;
}

static void toast_cassette(const char *text, uint32_t start_ms)
{
    const int width = toast_width(text);
    const int left = (SCREEN_WIDTH + 1 - width) / 2;
    aka_type_box(left - 1, 15, width + 2, 19, AKA_INK_CLEAR);
    aka_type_box(left, 16, width, 17, AKA_INK_DARK);
    aka_type_box(left + 2, 18, width - 4, 13, AKA_INK_CLEAR);
    const int box = width - 8;
    const int natural = aka_type_bold_width(text);
    if (natural <= box) {
        aka_type_bold(text, middle_of(left + 4, box, natural), 21, AKA_INK_DARK);
        return;
    }
    const aka_area_t before =
        aka_type_clip((aka_area_t){left + 4, 21 - BOLD_CLIP_ABOVE, box, BOLD_CLIP_HEIGHT});
    aka_type_bold(text, left + 4 - scrolled_since(start_ms, natural, box), 21, AKA_INK_DARK);
    (void)aka_type_clip(before);
}

static void toast_loud(const char *text, uint32_t start_ms)
{
    aka_type_rect(0, 11, SCREEN_WIDTH, 26, AKA_INK_CLEAR);
    aka_type_rect(0, 12, SCREEN_WIDTH, 24, AKA_INK_DARK);
    const int natural = aka_type_bold_width(text);
    if (natural <= TOAST_BOX_LOUD) {
        aka_type_stretch(text, 2, 15, TOAST_BOX_LOUD, 18, AKA_INK_CLEAR, NULL);
        return;
    }
    const aka_area_t before = aka_type_clip((aka_area_t){2, 15, TOAST_BOX_LOUD, 18});
    aka_type_stretch(text, 2 - scrolled_since(start_ms, natural, TOAST_BOX_LOUD), 15, natural, 18,
                     AKA_INK_CLEAR, NULL);
    (void)aka_type_clip(before);
}

void aka_look_toast_since(const char *text, uint32_t start_ms)
{
    aka_type_no_clip();
    if (aka_look() == AKA_LOOK_LOUD) {
        toast_loud(text, start_ms);
    } else {
        toast_cassette(text, start_ms);
    }
}

void aka_look_toast(const char *text)
{
    static scroll_t own; // of the text that was last shown this way
    text = text != NULL ? text : "";
    const uint32_t hash = hash_of(text, 0);
    if (own.text != hash) {
        own = (scroll_t){.text = hash, .start_ms = aka_ui_now_ms()};
    }
    aka_look_toast_since(text, own.start_ms);
}

// ---------------- notice and question ----------------

static void notice_title(const char *title)
{
    const aka_stretch_t how = {.max = 2};
    const int natural = aka_type_bold_width(title);
    if (natural <= 45) {
        aka_type_stretch(title, 33, 9, 45, 17, AKA_INK_DARK, &how);
        return;
    }
    const aka_area_t before = aka_type_clip((aka_area_t){33, 5, 45, 25});
    aka_type_stretch(title, 33 - aka_look_scroll(title, natural, 45), 9, natural, 17, AKA_INK_DARK,
                     &how);
    (void)aka_type_clip(before);
}

void aka_look_notice(aka_look_icon_t icon, const char *title, const char *text)
{
    title = title != NULL ? title : "";
    text = text != NULL ? text : "";
    if (aka_look() == AKA_LOOK_LOUD) {
        aka_look_fill(AKA_INK_DARK);
        aka_look_poster_ink(title, 2, 2, 80, 34, AKA_INK_CLEAR, 2);
        aka_type_rect(0, 39, SCREEN_WIDTH, 9, AKA_INK_CLEAR);
        aka_look_mini_centred(text, 2, 41, 80, AKA_INK_DARK);
        return;
    }
    aka_look_fill(AKA_INK_CLEAR);
    aka_type_box(0, 0, 84, 48, AKA_INK_DARK);
    aka_type_box(3, 3, 78, 42, AKA_INK_CLEAR);
    aka_look_icon(8, 7, icon, AKA_INK_DARK);
    notice_title(title);
    aka_type_rect(3, 32, 78, 1, AKA_INK_DARK);
    aka_look_mini_centred(text, 6, 37, 72, AKA_INK_DARK);
}

static void confirm_cassette(const char *title, const char *text)
{
    aka_look_fill(AKA_INK_CLEAR);
    aka_type_box(0, 0, 84, 48, AKA_INK_DARK);
    aka_type_box(3, 3, 78, 28, AKA_INK_CLEAR);
    aka_look_bold_centred(title, 5, 8, AKA_LOOK_TITLE_BOX, AKA_INK_DARK);
    aka_look_mini_centred(text, 5, 21, AKA_LOOK_TITLE_BOX, AKA_INK_DARK);
    // The knob for Yes, the menu button for No.
    aka_type_disc(8, 39, 4, AKA_INK_CLEAR);
    aka_type_disc(8, 39, 2, AKA_INK_DARK);
    aka_type_bold("Yes", 16, 36, AKA_INK_CLEAR);
    aka_type_box(46, 35, 9, 9, AKA_INK_CLEAR);
    for (int y = 37; y <= 41; y += 2) {
        aka_type_rect(48, y, 5, 1, AKA_INK_DARK);
    }
    aka_type_bold("No", 59, 36, AKA_INK_CLEAR);
}

static void confirm_loud(const char *title, const char *text)
{
    aka_look_fill(AKA_INK_CLEAR);
    aka_look_poster_ink(title, 2, 2, 80, 20, AKA_INK_DARK, 1);
    aka_look_mini_centred(text, 2, 26, 80, AKA_INK_DARK);
    aka_type_rect(0, 34, 41, 14, AKA_INK_DARK);
    aka_type_bold("Yes", 11, 37, AKA_INK_CLEAR);
    aka_type_rect(42, 34, 42, 1, AKA_INK_DARK);
    aka_type_bold("No", 57, 38, AKA_INK_DARK);
}

void aka_look_confirm(const char *title, const char *text)
{
    title = title != NULL ? title : "";
    text = text != NULL ? text : "";
    if (aka_look() == AKA_LOOK_LOUD) {
        confirm_loud(title, text);
    } else {
        confirm_cassette(title, text);
    }
}

// ---------------- progress ----------------

// Seconds the reels have turned: they stand still if nothing may move.
static float reel_seconds(void)
{
    if (!aka_ui_may_move()) {
        return 0.0f;
    }
    aka_ui_redraw_in(AKA_LOOK_REEL_MS);
    return (float)(aka_ui_now_ms() - kit.shown_ms) / 1000.0f;
}

// One of the two tape packs with `part` of the tape, and its hub.
static void reel(float cx, float part, float turned, float phase)
{
    const float radius = sqrtf(49.0f + part * 240.0f); // areas add up, as on a real reel
    aka_type_disc(cx, 29, radius, AKA_INK_DARK);
    aka_type_disc(cx, 29, 5.3f, AKA_INK_CLEAR);
    for (int i = 0; i < 6; i++) {
        const float angle = -turned * 9.0f / radius + phase + (float)i * PI_F / 3.0f;
        const float x = cosf(angle);
        const float y = sinf(angle);
        aka_type_line(cx + x * 3.6f, 29 + y * 3.6f, cx + x * 5, 29 + y * 5, AKA_INK_DARK);
    }
}

// The cassette with its label and both tape packs.
static void shell(const char *title, const char *hint, float done)
{
    aka_look_fill(AKA_INK_CLEAR);
    aka_type_box(0, 0, 84, 48, AKA_INK_DARK);
    aka_type_box(3, 2, 78, 18, AKA_INK_CLEAR);
    aka_look_bold_in(title, 6, 5, 72, AKA_INK_DARK);
    aka_look_mini_in(hint, 6, 14, 72, AKA_INK_DARK);
    aka_type_box(12, 21, 60, 17, AKA_INK_CLEAR);
    (void)aka_type_clip((aka_area_t){13, 22, 58, 15});
    const float turned = reel_seconds();
    reel(26, 1.0f - done, turned, 0.0f);
    reel(57, done, turned, 1.0f);
    aka_type_no_clip();
}

#define HINT_BOX 50

void aka_look_progress(const char *title, const char *hint, int percent)
{
    title = title != NULL ? title : "";
    hint = hint != NULL ? hint : "";
    percent = percent < 0 ? 0 : (percent > 100 ? 100 : percent);
    char number[8];
    snprintf(number, sizeof(number), "%d%%", percent);
    const float done = (float)percent / 100.0f;
    if (aka_look() != AKA_LOOK_LOUD) {
        shell(title, hint, done);
        aka_look_mini_centred(number, 2, 41, 80, AKA_INK_CLEAR);
        return;
    }
    aka_look_fill(AKA_INK_CLEAR);
    const aka_stretch_t how = {.max = 5};
    aka_type_stretch(number, 2, 2, 80, 36, AKA_INK_DARK, &how);
    const int hint_width = aka_type_mini_width(hint);
    const int hint_box = hint_width < HINT_BOX ? hint_width : HINT_BOX;
    aka_look_mini_in(title, 1, 42, 82 - hint_box - 3, AKA_INK_DARK);
    aka_look_mini_right(hint, 83, 42, hint_box, AKA_INK_DARK);
    aka_type_rect(0, 0, (84 * percent + 50) / 100, SCREEN_HEIGHT, AKA_INK_FLIP);
}

// ---------------- a letter of a long list ----------------

#define STROKE_WIDE 2 // of a bold letter that is one stroke, as "I"

// The letter as large as the box. One stroke cannot be widened, so it is put in
// the middle as it comes out.
static void big_letter(const char *letter, int x, int y, int width, int height, aka_ink_t ink)
{
    static const aka_stretch_t HEAVY = {.max = 8};
    if (aka_type_bold_width(letter) <= STROKE_WIDE) {
        x += (width - STROKE_WIDE * (height / AKA_TYPE_BOLD_HEIGHT)) / 2;
    }
    aka_type_stretch(letter, x, y, width, height, ink, &HEAVY);
}

void aka_look_letter(const char *letter)
{
    letter = letter != NULL ? letter : "";
    aka_look_rows_restart(); // the list that comes back is far from where it was
    if (aka_look() == AKA_LOOK_LOUD) {
        aka_look_fill(AKA_INK_DARK);
        big_letter(letter, 20, 4, 44, 40, AKA_INK_CLEAR);
        return;
    }
    // The letter on the card of a divider.
    aka_look_fill(AKA_INK_CLEAR);
    aka_type_box(0, 0, 84, 48, AKA_INK_DARK);
    aka_type_box(3, 3, 78, 42, AKA_INK_CLEAR);
    big_letter(letter, 27, 9, 30, 30, AKA_INK_DARK);
}

// ---------------- picker ----------------

#define CHAR_BYTES 5
#define LETTERS_SHOWN 4 // on each side of the chosen one

// Character `index` of `letters`, going round.
static void letter_at(const char *letters, int index, char out[CHAR_BYTES])
{
    out[0] = '\0';
    const int count = aka_ui_chars(letters);
    if (count == 0) {
        return;
    }
    for (index = ((index % count) + count) % count; index > 0; index--) {
        letters += aka_ui_char_bytes(letters);
    }
    const size_t length = aka_ui_char_bytes(letters);
    memcpy(out, letters, length);
    out[length] = '\0';
}

static bool cursor_on(void)
{
    if (!aka_ui_may_move()) {
        return true;
    }
    const uint32_t at = (aka_ui_now_ms() - kit.shown_ms) % 1000;
    aka_ui_redraw_in(at < 600 ? 600 - at : 1000 - at);
    return at < 600;
}

// What is typed, its end in view, and the cursor after it.
static void typed(const char *text, int x, int y, int box, aka_ink_t ink, aka_ink_t cursor)
{
    const int width = aka_type_bold_width(text);
    const int left = width > box - 4 ? x + box - 4 - width : x;
    const aka_area_t before =
        aka_type_clip((aka_area_t){x, y - BOLD_CLIP_ABOVE, box, BOLD_CLIP_HEIGHT});
    aka_type_bold(text, left, y, ink);
    if (cursor_on()) {
        aka_type_rect(width > 0 ? left + width + 1 : left, y, 2, 7, cursor);
    }
    (void)aka_type_clip(before);
}

static void picker_cassette(const char *text, const char *letters, int selected)
{
    char letter[CHAR_BYTES];
    aka_look_fill(AKA_INK_CLEAR);
    aka_type_box(0, 0, 84, 18, AKA_INK_DARK);
    aka_type_box(3, 3, 78, 12, AKA_INK_CLEAR);
    typed(text, 6, 6, 74, AKA_INK_DARK, AKA_INK_DARK);
    for (int k = -LETTERS_SHOWN; k <= LETTERS_SHOWN; k++) {
        letter_at(letters, selected + k, letter);
        if (k != 0) {
            aka_type_bold(letter, 40 + k * 11 + (k > 0 ? 3 : -3), 30, AKA_INK_DARK);
            continue;
        }
        const aka_stretch_t how = {.max = 3};
        aka_type_box(33, 21, 18, 25, AKA_INK_DARK);
        aka_type_stretch(letter, 37, 24, 10, 19, AKA_INK_CLEAR, &how);
    }
}

static void picker_loud(const char *text, const char *letters, int selected)
{
    static const aka_stretch_t BIG = {.max = 6};
    static const aka_stretch_t SIDE = {.max = 2};
    char letter[CHAR_BYTES];
    aka_look_fill(AKA_INK_DARK);
    letter_at(letters, selected, letter);
    aka_type_stretch(letter, 27, 1, 30, 35, AKA_INK_CLEAR, &BIG);
    letter_at(letters, selected - 1, letter);
    aka_type_stretch(letter, 7, 10, 12, 17, AKA_INK_CLEAR, &SIDE);
    letter_at(letters, selected + 1, letter);
    aka_type_stretch(letter, 65, 10, 12, 17, AKA_INK_CLEAR, &SIDE);
    aka_type_rect(0, 38, SCREEN_WIDTH, 10, AKA_INK_CLEAR);
    typed(text, 2, 40, 80, AKA_INK_DARK, AKA_INK_DARK);
}

void aka_look_picker(const char *text, const char *letters, int selected)
{
    text = text != NULL ? text : "";
    letters = letters != NULL ? letters : "";
    if (aka_look() == AKA_LOOK_LOUD) {
        picker_loud(text, letters, selected);
    } else {
        picker_cassette(text, letters, selected);
    }
}
