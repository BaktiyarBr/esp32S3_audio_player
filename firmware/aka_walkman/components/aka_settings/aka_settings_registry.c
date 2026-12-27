// Declared settings and menu rows. Written only by constructors, before any
// task. Plain C, tested on the host.
#include <string.h>

#include "aka_settings.h"

// Both sorted: the settings by key, the rows by (order, label).
static aka_setting_t *settings;
static aka_setting_item_t *items;

void aka_setting_register(aka_setting_t *setting)
{
    aka_setting_t **slot = &settings;
    while (*slot != NULL && strcmp((*slot)->key, setting->key) <= 0) {
        slot = &(*slot)->next;
    }
    setting->next = *slot;
    *slot = setting;
}

const aka_setting_t *aka_settings_find(const char *key)
{
    const aka_setting_t *setting = settings;
    while (key != NULL && setting != NULL && strcmp(setting->key, key) != 0) {
        setting = setting->next;
    }
    return key != NULL ? setting : NULL;
}

const char *aka_settings_next_key(const char *after)
{
    const aka_setting_t *setting = settings;
    while (after != NULL && setting != NULL && strcmp(setting->key, after) <= 0) {
        setting = setting->next;
    }
    return setting != NULL ? setting->key : NULL;
}

static bool goes_before(const aka_setting_item_t *a, const aka_setting_item_t *b)
{
    if (a->order != b->order) {
        return a->order < b->order;
    }
    return strcmp(a->label, b->label) < 0;
}

void aka_setting_item_register(aka_setting_item_t *item)
{
    aka_setting_item_t **slot = &items;
    while (*slot != NULL && !goes_before(item, *slot)) {
        slot = &(*slot)->next;
    }
    item->next = *slot;
    *slot = item;
}

int aka_settings_items(const aka_setting_item_t **out, int max)
{
    int count = 0;
    for (const aka_setting_item_t *item = items; item != NULL && count < max; item = item->next) {
        out[count++] = item;
    }
    return count;
}
