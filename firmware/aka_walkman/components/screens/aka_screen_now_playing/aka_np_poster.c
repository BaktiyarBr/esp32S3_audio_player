// Loud type's posters, as `poster` in design/lcd/looks.js: lines of about the
// same width that each fill the box, whose letters can stand as high as the
// bands of the sound. A line too long for that scrolls. UI task only, whose
// stack is small: what is worked with is static. Plain C, tested on the host.
#include <string.h>

#include "aka_np_priv.h"

#define LINE_BYTES AKA_SESSION_TEXT_MAX
#define LINES_MAX 3
#define WORDS_MAX 32
#define LINE_GAP 2
#define ONE_LINE_CHARS 9  // a shorter title stays whole
#define TWO_LINE_CHARS 18 // a longer one may take three lines

_Static_assert(AKA_NP_LINE_POSTER + LINES_MAX <= AKA_NP_LINE_COUNT, "a place to scroll per line");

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

// The letters of one line: each takes the next band.
typedef struct {
    const uint8_t *levels;
    int first; // the band of the line's first letter
} bands_t;

// Characters of UTF-8 text.
static int characters(const char *text)
{
    int count = 0;
    for (; *text != '\0'; text++) {
        count += ((unsigned char)*text & 0xC0) != 0x80;
    }
    return count;
}

// Copies the whole characters of [from, to) that fit.
static void copy_part(char out[LINE_BYTES], const char *from, const char *to)
{
    size_t length = (size_t)(to - from);
    if (length >= LINE_BYTES) {
        length = LINE_BYTES - 1;
        while (length > 0 && ((unsigned char)from[length] & 0xC0) == 0x80) {
            length--;
        }
    }
    memcpy(out, from, length);
    out[length] = '\0';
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

static lines_t split(const char *text, const words_t *words)
{
    const int chars = characters(text);
    int count = 1;
    if (chars > ONE_LINE_CHARS) {
        count = chars > TWO_LINE_CHARS ? LINES_MAX : 2;
        count = count > words->count ? words->count : count;
    }
    lines_t trial = {.count = count};
    lines_t best = trial;
    int score = INT32_MAX;
    balance(words, &trial, 0, 0, 0, &best, &score);
    best.first[count] = words->count;
    return best;
}

// Half of the box stands, the other half moves with the letter's band.
static float grow_of(int index, int count, void *ctx)
{
    (void)count;
    const bands_t *bands = ctx;
    const int band = (bands->first + index) % AKA_BANDS_COUNT;
    return 0.5f + 0.5f * (float)bands->levels[band] / (float)AKA_BANDS_FULL;
}

void aka_np_poster(const char *text, int x, int y, int width, int height, aka_ink_t ink,
                   const uint8_t levels[AKA_BANDS_COUNT])
{
    static words_t words;
    static char line[LINE_BYTES];
    if (text == NULL || *text == '\0') {
        return;
    }
    split_words(text, &words);
    const lines_t lines = split(text, &words);
    const int high = (height - LINE_GAP * (lines.count - 1)) / lines.count;
    int band = 0;
    for (int i = 0; i < lines.count; i++) {
        const int past = lines.first[i + 1];
        const char *end = past < words.count ? words.start[past] - 1 : words.end;
        copy_part(line, words.start[lines.first[i]], end);
        bands_t bands = {.levels = levels, .first = band};
        band += characters(line);
        const aka_stretch_t how = {
            .top = lines.count == 2 && i == 0,
            // Three lines are too small to move.
            .grow = levels != NULL && lines.count < LINES_MAX ? grow_of : NULL,
            .ctx = &bands,
        };
        const int top = y + i * (high + LINE_GAP);
        const int natural = aka_type_bold_width(line);
        if (natural <= width) {
            aka_type_stretch(line, x, top, width, high, ink, &how);
            continue;
        }
        const aka_area_t before = aka_type_clip((aka_area_t){x, top, width, high});
        const int offset = aka_np_scroll(AKA_NP_LINE_POSTER + i, line, natural, width);
        aka_type_stretch(line, x - offset, top, natural, high, ink, &how);
        (void)aka_type_clip(before);
    }
}
