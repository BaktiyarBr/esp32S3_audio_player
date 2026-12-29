// Input bytes to lines. A line ends at LF, CR or CR LF. Backspace and DEL remove
// one character. Text is printable ASCII, tab and UTF-8 (paths on the SD card);
// any other byte spoils the line. Plain C, tested on the host.
#include "aka_console_priv.h"

#define ASCII_BACKSPACE 0x08
#define ASCII_DELETE 0x7f
#define ASCII_FIRST_PRINTABLE 0x20
#define UTF8_FIRST_NON_ASCII 0x80
#define UTF8_CONTINUATION_MASK 0xc0
#define UTF8_CONTINUATION_BITS 0x80

static bool is_continuation(uint8_t byte)
{
    return (byte & UTF8_CONTINUATION_MASK) == UTF8_CONTINUATION_BITS;
}

// How many bytes follow a UTF-8 lead byte, or -1 if it cannot lead.
static int continuations_after(uint8_t lead)
{
    if (lead >= 0xc2 && lead <= 0xdf) {
        return 1;
    }
    if (lead >= 0xe0 && lead <= 0xef) {
        return 2;
    }
    if (lead >= 0xf0 && lead <= 0xf4) {
        return 3;
    }
    return -1;
}

static bool accept_text_byte(aka_line_t *line, uint8_t byte)
{
    if (line->utf8_missing > 0) {
        line->utf8_missing--;
        return is_continuation(byte);
    }
    if (byte < UTF8_FIRST_NON_ASCII) {
        return byte >= ASCII_FIRST_PRINTABLE || byte == '\t';
    }
    int continuations = continuations_after(byte);
    line->utf8_missing = continuations > 0 ? (uint8_t)continuations : 0;
    return continuations > 0;
}

static aka_line_event_t end_of_line(const aka_line_t *line)
{
    if (line->bad) {
        return AKA_LINE_BAD;
    }
    if (line->too_long) {
        return AKA_LINE_TOO_LONG;
    }
    return line->utf8_missing > 0 ? AKA_LINE_BAD : AKA_LINE_DONE;
}

static aka_line_event_t erase_character(aka_line_t *line)
{
    if (line->length == 0) {
        return AKA_LINE_IGNORED;
    }
    do {
        line->length--;
    } while (line->length > 0 && is_continuation((uint8_t)line->text[line->length]));
    line->text[line->length] = '\0';
    line->utf8_missing = 0;
    return AKA_LINE_ERASED;
}

aka_line_event_t aka_console_line_feed(aka_line_t *line, uint8_t byte)
{
    const bool second_of_crlf = line->after_cr && byte == '\n';
    line->after_cr = byte == '\r';
    if (second_of_crlf) {
        return AKA_LINE_IGNORED;
    }
    if (byte == '\r' || byte == '\n') {
        return end_of_line(line);
    }
    if (line->bad || line->too_long) {
        return AKA_LINE_IGNORED;
    }
    if (byte == ASCII_BACKSPACE || byte == ASCII_DELETE) {
        return erase_character(line);
    }
    if (!accept_text_byte(line, byte)) {
        line->bad = true;
        return AKA_LINE_IGNORED;
    }
    if (line->length == AKA_CONSOLE_LINE_MAX) {
        line->too_long = true;
        return AKA_LINE_IGNORED;
    }
    line->text[line->length++] = (char)byte;
    line->text[line->length] = '\0';
    return AKA_LINE_ADDED;
}

void aka_console_line_reset(aka_line_t *line)
{
    // A LF that follows the CR of this line still belongs to it.
    *line = (aka_line_t){.after_cr = line->after_cr};
}
