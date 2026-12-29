#include "look_spy.h"

#include <stdio.h>
#include <string.h>

#include "aka_look_priv.h"

look_spy_t look_spy;

static char toast[LOOK_SPY_TEXT_BYTES];

void __real_aka_look_frame_begin(void);
void __real_aka_look_rows(const aka_look_list_t *list);
void __real_aka_look_notice(aka_look_icon_t icon, const char *title, const char *text);
void __real_aka_look_confirm(const char *title, const char *text);
void __real_aka_look_progress(const char *title, const char *hint, int percent);
void __real_aka_look_picker(const char *text, const char *letters, int selected);
void __real_aka_look_letter(const char *letter);
void __real_aka_look_poster(int x, int y, int width, int height, const char *text);
void __real_aka_look_toast_since(const char *text, uint32_t start_ms);
void __real_aka_type_mini(const char *text, int x, int y, aka_ink_t ink);
void __real_aka_type_bold(const char *text, int x, int y, aka_ink_t ink);
void __real_aka_type_stretch(const char *text, int x, int y, int width, int height, aka_ink_t ink,
                             const aka_stretch_t *how);

static void keep(char *out, size_t size, const char *text)
{
    snprintf(out, size, "%s", text != NULL ? text : "");
}

static void log_text(const char *text)
{
    const size_t used = strlen(look_spy.drawn);
    snprintf(look_spy.drawn + used, sizeof(look_spy.drawn) - used, "%s|", text);
}

void __wrap_aka_look_frame_begin(void)
{
    memset(&look_spy, 0, sizeof(look_spy));
    toast[0] = '\0';
    __real_aka_look_frame_begin();
}

void __wrap_aka_look_rows(const aka_look_list_t *list)
{
    look_spy.kind = LOOK_SPY_ROWS;
    look_spy.count = list->count;
    look_spy.selected = list->selected;
    look_spy.values = list->values;
    look_spy.editing = list->editing;
    for (int i = 0; i < list->count && i < LOOK_SPY_ROWS_MAX; i++) {
        const aka_look_row_t row = list->row(i, list->ctx);
        keep(look_spy.labels[i], LOOK_SPY_ROW_BYTES, row.label);
        keep(look_spy.row_values[i], LOOK_SPY_ROW_BYTES, row.value);
    }
    __real_aka_look_rows(list);
}

void __wrap_aka_look_notice(aka_look_icon_t icon, const char *title, const char *text)
{
    look_spy.kind = LOOK_SPY_NOTICE;
    look_spy.icon = icon;
    keep(look_spy.title, sizeof(look_spy.title), title);
    keep(look_spy.text, sizeof(look_spy.text), text);
    __real_aka_look_notice(icon, title, text);
}

void __wrap_aka_look_confirm(const char *title, const char *text)
{
    look_spy.kind = LOOK_SPY_CONFIRM;
    keep(look_spy.title, sizeof(look_spy.title), title);
    keep(look_spy.text, sizeof(look_spy.text), text);
    __real_aka_look_confirm(title, text);
}

void __wrap_aka_look_progress(const char *title, const char *hint, int percent)
{
    look_spy.kind = LOOK_SPY_PROGRESS;
    look_spy.percent = percent;
    keep(look_spy.title, sizeof(look_spy.title), title);
    keep(look_spy.text, sizeof(look_spy.text), hint);
    __real_aka_look_progress(title, hint, percent);
}

void __wrap_aka_look_picker(const char *text, const char *letters, int selected)
{
    look_spy.kind = LOOK_SPY_PICKER;
    look_spy.letter = selected;
    keep(look_spy.text, sizeof(look_spy.text), text);
    __real_aka_look_picker(text, letters, selected);
}

void __wrap_aka_look_letter(const char *letter)
{
    look_spy.kind = LOOK_SPY_LETTER;
    keep(look_spy.text, sizeof(look_spy.text), letter);
    __real_aka_look_letter(letter);
}

void __wrap_aka_look_poster(int x, int y, int width, int height, const char *text)
{
    log_text(text);
    __real_aka_look_poster(x, y, width, height, text);
}

void __wrap_aka_look_toast_since(const char *text, uint32_t start_ms)
{
    keep(toast, sizeof(toast), text);
    __real_aka_look_toast_since(text, start_ms);
}

void __wrap_aka_type_mini(const char *text, int x, int y, aka_ink_t ink)
{
    log_text(text);
    __real_aka_type_mini(text, x, y, ink);
}

void __wrap_aka_type_bold(const char *text, int x, int y, aka_ink_t ink)
{
    log_text(text);
    __real_aka_type_bold(text, x, y, ink);
}

void __wrap_aka_type_stretch(const char *text, int x, int y, int width, int height, aka_ink_t ink,
                             const aka_stretch_t *how)
{
    log_text(text);
    __real_aka_type_stretch(text, x, y, width, height, ink, how);
}

const char *look_spy_toast(void)
{
    return toast;
}

bool look_spy_drew(const char *text)
{
    char whole[LOOK_SPY_TEXT_BYTES + 2];
    snprintf(whole, sizeof(whole), "%s|", text);
    for (const char *at = strstr(look_spy.drawn, whole); at != NULL; at = strstr(at + 1, whole)) {
        if (at == look_spy.drawn || at[-1] == '|') {
            return true;
        }
    }
    return false;
}

const char *look_spy_row(int index)
{
    static char rows[4][2 * LOOK_SPY_ROW_BYTES];
    static int next;
    char *out = rows[next++ % 4];
    out[0] = '\0';
    if (index >= 0 && index < look_spy.count && index < LOOK_SPY_ROWS_MAX) {
        snprintf(out, sizeof(rows[0]), "%s%s%s", look_spy.labels[index],
                 look_spy.row_values[index][0] != '\0' ? "=" : "", look_spy.row_values[index]);
    }
    return out;
}
