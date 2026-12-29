// Keys shared by the screens. Plain C, tested on the host.
#include "aka_extra_priv.h"

bool aka_extra_close_on_select(const aka_event_key_t *key, aka_extra_screen_t screen)
{
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH) {
        return false;
    }
    aka_extra_close(screen);
    return true;
}
