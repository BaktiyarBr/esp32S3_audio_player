// See spk_keys.h.
#include "spk_keys.h"

static spk_do_t short_step(bool next)
{
    return next ? SPK_DO_FORWARD : SPK_DO_BACK;
}

static spk_do_t long_step(bool next)
{
    return next ? SPK_DO_CHAPTER_NEXT : SPK_DO_CHAPTER_PREV;
}

static spk_key_t event(spk_key_t key, bool next, aka_key_action_t action, uint32_t now_ms,
                       spk_do_t *act)
{
    switch (action) {
    case AKA_KEY_PRESS:
        return (spk_key_t){.down = true};
    case AKA_KEY_LONG:
        key.longed = true;
        if (key.wanted && !key.done) {
            *act = long_step(next);
            key.done = true;
        }
        break;
    case AKA_KEY_RELEASE:
        if (key.wanted && !key.done) {
            *act = short_step(next);
            key.done = true;
        }
        key.down = false;
        key.released = true;
        key.released_ms = now_ms;
        break;
    default:
        break;
    }
    return key;
}

static spk_key_t command(spk_key_t key, bool next, uint32_t now_ms, spk_do_t *act)
{
    const bool just = key.released && now_ms - key.released_ms <= SPK_KEYS_LATE_MS;
    if (!key.down && !just) {
        *act = short_step(next);
    } else if (key.done) {
        // repeats of a press that has had its effect
    } else if (key.longed) {
        *act = long_step(next);
        key.done = true;
    } else if (key.down) {
        key.wanted = true; // short or long: the key will tell
    } else {
        *act = short_step(next);
        key.done = true;
    }
    return key;
}

spk_keys_t spk_keys_event(spk_keys_t keys, const aka_event_key_t *key, uint32_t now_ms,
                          spk_do_t *act)
{
    *act = SPK_DO_NOTHING;
    if (key->key == AKA_KEY_MX2) {
        keys.prev = event(keys.prev, false, key->action, now_ms, act);
    } else if (key->key == AKA_KEY_MX3) {
        keys.next = event(keys.next, true, key->action, now_ms, act);
    }
    return keys;
}

spk_keys_t spk_keys_command(spk_keys_t keys, bool next, uint32_t now_ms, spk_do_t *act)
{
    *act = SPK_DO_NOTHING;
    if (next) {
        keys.next = command(keys.next, true, now_ms, act);
    } else {
        keys.prev = command(keys.prev, false, now_ms, act);
    }
    return keys;
}
