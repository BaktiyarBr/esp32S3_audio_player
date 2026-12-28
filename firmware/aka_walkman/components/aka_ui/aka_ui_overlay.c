// Toast and popup over the current screen, drawn by the looks' kit.
#include <string.h>

#include "aka_look_priv.h"
#include "aka_ui_priv.h"

void aka_ui_toast_draw(const char *text, uint32_t start_ms)
{
    aka_look_toast_since(text, start_ms);
}

// Bytes of the words at the start of `text` that fit into the title, which is
// left in `title`; 0 if not even the first one does.
static size_t title_words(const char *text, char title[AKA_UI_TEXT_BYTES])
{
    size_t fits = 0;
    for (const char *space = strchr(text, ' '); space != NULL; space = strchr(space + 1, ' ')) {
        memcpy(title, text, (size_t)(space - text));
        title[space - text] = '\0';
        if (aka_type_bold_width(title) > AKA_LOOK_TITLE_BOX) {
            break;
        }
        fits = (size_t)(space - text);
    }
    title[fits] = '\0';
    return fits;
}

// A line break parts title and detail; else the words do as they fit.
void aka_ui_popup_draw(const char *text)
{
    static char title[AKA_UI_TEXT_BYTES]; // the UI task's own
    const char *detail = "";
    const char *line = strchr(text, '\n');
    size_t used = 0;
    if (line != NULL) {
        used = (size_t)(line - text);
        detail = line + 1;
    } else if (aka_type_bold_width(text) > AKA_LOOK_TITLE_BOX) {
        used = title_words(text, title);
        detail = used > 0 ? text + used + 1 : "";
    }
    if (used == 0 && line == NULL) {
        aka_look_confirm(text, ""); // it fits, or one long word: it scrolls
        return;
    }
    memcpy(title, text, used);
    title[used] = '\0';
    aka_look_confirm(title, detail);
}
