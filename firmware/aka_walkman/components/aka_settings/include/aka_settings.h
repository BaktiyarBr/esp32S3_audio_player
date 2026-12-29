// Settings kept in NVS. A component declares a setting, and a row in the
// settings menu, without any edit here:
//
//   AKA_SETTING(boot_mode, STRING, "local", 1, 15, 0);
//   AKA_SETTING_ITEM(boot_mode, "Boot mode", 200);
//
// and lists aka_settings in its PRIV_REQUIRES. All settings share one NVS
// namespace, which a factory reset erases. A value that is missing, damaged or
// out of range reads as the default.
//
// Every accepted set posts AKA_EVENT_SETTING_CHANGED with the key. Every call
// may come from any task except the audio feed task, the player task and the
// event loop task (a set of a playback setting waits for the player).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_events.h"
#include "esp_err.h"

#define AKA_SETTING_STRING_MAX 511 // bytes without the terminator: a path of a track
#define AKA_SETTING_TEXT_MAX (AKA_SETTING_STRING_MAX + 1)

// Write-only for the user: aka_settings_show() gives "***".
#define AKA_SETTING_SECRET 0x1u

typedef enum {
    AKA_SETTING_INT,
    AKA_SETTING_BOOL, // 0 or 1
    AKA_SETTING_STRING,
} aka_setting_type_t;

// Registry node; only AKA_SETTING creates these.
typedef struct aka_setting {
    const char *key;
    aka_setting_type_t type;
    int32_t def_int;
    const char *def_str;
    int32_t min; // of the value, or of a string's length
    int32_t max;
    uint32_t flags;
    bool loaded; // `value` / `text` hold what was read from NVS
    int32_t value;
    char *text;
    struct aka_setting *next;
} aka_setting_t;

void aka_setting_register(aka_setting_t *setting);

#define AKA_SETTING_DEF_INT(v) .def_int = (v)
#define AKA_SETTING_DEF_BOOL(v) .def_int = (v)
#define AKA_SETTING_DEF_STRING(v) .def_str = (v)

// `key` is a plain word of at most 15 characters (the limit of NVS and of the
// change event), `type` is INT, BOOL or STRING. A STRING takes its length
// limits as `min` and `max`.
#define AKA_SETTING(key_, type_, default_, min_, max_, flags_)                        \
    static aka_setting_t aka_setting_node_##key_ = {                                  \
        .key = #key_, .type = AKA_SETTING_##type_, AKA_SETTING_DEF_##type_(default_), \
        .min = (min_), .max = (max_), .flags = (flags_)};                             \
    __attribute__((constructor)) static void aka_setting_register_##key_(void)        \
    {                                                                                 \
        aka_setting_register(&aka_setting_node_##key_);                               \
    }                                                                                 \
    _Static_assert(sizeof(#key_) <= AKA_EVENT_SETTING_KEY_LEN, "setting key too long")

// Registry node; only AKA_SETTING_ITEM creates these.
typedef struct aka_setting_item {
    const char *target; // a setting's key, else a screen's name
    const char *label;  // shown as it is, or looked up in the string table
    int order;
    struct aka_setting_item *next;
} aka_setting_item_t;

void aka_setting_item_register(aka_setting_item_t *item);

#define AKA_SETTING_ITEM_NODE(target_, label_, order_, id_)                          \
    static aka_setting_item_t aka_setting_item_node_##id_ = {                        \
        .target = (target_), .label = (label_), .order = (order_)};                  \
    __attribute__((constructor)) static void aka_setting_item_register_##id_(void)   \
    {                                                                                \
        aka_setting_item_register(&aka_setting_item_node_##id_);                     \
    }                                                                                \
    _Static_assert(sizeof(label_) > 1, "a settings row needs a label")
#define AKA_SETTING_ITEM_ID(target_, label_, order_, id_) \
    AKA_SETTING_ITEM_NODE(target_, label_, order_, id_)

// A row of the settings menu. A setting's row shows and changes its value; a
// screen's row opens that screen. Rows are listed by ascending order.
#define AKA_SETTING_ITEM(key_or_screen_, label_, order_) \
    AKA_SETTING_ITEM_ID(#key_or_screen_, label_, order_, __COUNTER__)

// The rows in menu order; returns how many of them fit into `items`.
int aka_settings_items(const aka_setting_item_t **items, int max);

// NULL for an unknown key.
const aka_setting_t *aka_settings_find(const char *key);

// ESP_ERR_NOT_FOUND: unknown key. ESP_ERR_INVALID_ARG: not of this type.
esp_err_t aka_settings_get_int(const char *key, int32_t *out);
// The real value, secrets too: only for the component that owns it.
esp_err_t aka_settings_get_str(const char *key, char *out, size_t size);

// ESP_ERR_INVALID_ARG: out of range. An NVS error is returned as it is; the
// value then holds until the next restart.
esp_err_t aka_settings_set_int(const char *key, int32_t value);
esp_err_t aka_settings_set_str(const char *key, const char *value);
// A value as typed: a number, on/off for a BOOL, any text for a STRING.
esp_err_t aka_settings_set_text(const char *key, const char *text);

// The value as shown to the user; "***" for a secret that is set.
esp_err_t aka_settings_show(const char *key, char *out, size_t size);
// Keys in alphabetical order: the first one for NULL, NULL after the last.
const char *aka_settings_next_key(const char *after);

// Factory reset: erases every setting and the saved queue. Nothing is saved
// after this; restart with aka_settings_reboot(). An error means that the
// settings are still there; a queue file that would not go is only logged.
esp_err_t aka_settings_reset(void);
// Restarts after the shutdown handlers, a moment after this returns.
esp_err_t aka_settings_reboot(void);
// Both, from a task of its own: for a caller with little stack. If the reset
// fails there is no restart and `failed` (NULL allowed) is called in that task.
esp_err_t aka_settings_request_reset(void (*failed)(void));
