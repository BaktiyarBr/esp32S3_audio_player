// Screens and menu entries. Written only by constructors, before any task.
#include <string.h>

#include "aka_ui_priv.h"

static aka_screen_t *screens;
// Sorted by (order, title).
static aka_menu_item_t *menu_items;

void aka_screen_register(aka_screen_t *screen)
{
    screen->next = screens;
    screens = screen;
}

const aka_screen_t *aka_screen_find(const char *name)
{
    const aka_screen_t *screen = screens;
    while (screen != NULL && strcmp(screen->name, name) != 0) {
        screen = screen->next;
    }
    return screen;
}

static int compare(const aka_menu_item_t *a, const aka_menu_item_t *b)
{
    if (a->order != b->order) {
        return a->order < b->order ? -1 : 1;
    }
    return strcmp(a->title, b->title);
}

void aka_menu_item_register(aka_menu_item_t *item)
{
    aka_menu_item_t **slot = &menu_items;
    while (*slot != NULL && compare(*slot, item) <= 0) {
        slot = &(*slot)->next;
    }
    item->next = *slot;
    *slot = item;
}

int aka_menu_items(const aka_menu_item_t **items, int max)
{
    int count = 0;
    for (const aka_menu_item_t *item = menu_items; item != NULL && count < max;
         item = item->next) {
        items[count++] = item;
    }
    return count;
}
