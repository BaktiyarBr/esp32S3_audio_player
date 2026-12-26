// The character picker's state.
#include <string.h>

#include "browse_picker.h"

static const char *const LABELS[AKA_BROWSE_PICK_COUNT] = {
    "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k",   "l",  "m",
    "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x",   "y",  "z",
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "_",   "DEL", "OK",
};

aka_browse_picker_t aka_browse_picker_init(const char *text)
{
    aka_browse_picker_t picker = {.at = AKA_BROWSE_PICK_OK};
    aka_browse_copy(picker.text, sizeof(picker.text), text);
    return picker;
}

aka_browse_picker_t aka_browse_picker_turn(aka_browse_picker_t picker, int steps)
{
    const int at = (picker.at + steps % AKA_BROWSE_PICK_COUNT) % AKA_BROWSE_PICK_COUNT;
    picker.at = at < 0 ? at + AKA_BROWSE_PICK_COUNT : at;
    return picker;
}

// Characters, not bytes.
static int characters(const char *text)
{
    int count = 0;
    for (; *text != '\0'; text++) {
        count += ((unsigned char)*text & 0xc0) != 0x80;
    }
    return count;
}

static aka_browse_picker_t erase(aka_browse_picker_t picker)
{
    size_t length = strlen(picker.text);
    if (length > 0) {
        do {
            length--;
        } while (length > 0 && ((unsigned char)picker.text[length] & 0xc0) == 0x80);
        picker.text[length] = '\0';
    }
    return picker;
}

aka_browse_picker_t aka_browse_picker_push(aka_browse_picker_t picker, bool *submit)
{
    *submit = picker.at == AKA_BROWSE_PICK_OK;
    if (*submit) {
        return picker;
    }
    if (picker.at == AKA_BROWSE_PICK_DELETE) {
        return erase(picker);
    }
    const size_t length = strlen(picker.text);
    if (characters(picker.text) < AKA_BROWSE_PICKER_CHARS && length + 1 < sizeof(picker.text)) {
        picker.text[length] = picker.at == AKA_BROWSE_PICK_SPACE ? ' ' : LABELS[picker.at][0];
        picker.text[length + 1] = '\0';
    }
    return picker;
}

const char *aka_browse_picker_label(int at)
{
    return at >= 0 && at < AKA_BROWSE_PICK_COUNT ? LABELS[at] : "";
}
