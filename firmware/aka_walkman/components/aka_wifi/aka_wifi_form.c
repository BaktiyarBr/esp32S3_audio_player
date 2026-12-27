// The text work of the portal: what a form sends, and names of networks as
// HTML. Both come from outside. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_wifi_portal.h"

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

// false: it does not fit, or has a broken escape or a zero byte.
static bool decode(const char *from, const char *end, char *out, size_t size)
{
    size_t length = 0;
    while (from < end) {
        char c = *from++;
        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            const int high = end - from >= 2 ? hex_digit(from[0]) : -1;
            const int low = high >= 0 ? hex_digit(from[1]) : -1;
            if (low < 0 || (high == 0 && low == 0)) {
                return false;
            }
            c = (char)(high * 16 + low);
            from += 2;
        }
        if (length + 1 >= size) {
            return false;
        }
        out[length++] = c;
    }
    out[length] = '\0';
    return true;
}

bool aka_wifi_form_field(const char *body, const char *name, char *out, size_t size)
{
    const size_t name_length = strlen(name);
    out[0] = '\0';
    while (body != NULL && *body != '\0') {
        const char *end = strchr(body, '&');
        end = end != NULL ? end : body + strlen(body);
        if (strncmp(body, name, name_length) == 0 && body[name_length] == '=') {
            if (decode(body + name_length + 1, end, out, size)) {
                return true;
            }
            out[0] = '\0';
            return false;
        }
        body = *end == '&' ? end + 1 : end;
    }
    return false;
}

static const char *entity(char c)
{
    switch (c) {
    case '&':
        return "&amp;";
    case '<':
        return "&lt;";
    case '>':
        return "&gt;";
    case '"':
        return "&quot;";
    case '\'':
        return "&#39;";
    default:
        return NULL;
    }
}

void aka_wifi_html_escape(const char *text, char *out, size_t size)
{
    size_t length = 0;
    for (; *text != '\0'; text++) {
        const char plain[] = {*text, '\0'};
        const char *as = entity(*text);
        as = as != NULL ? as : plain;
        const size_t more = strlen(as);
        if (length + more >= size) {
            break; // never half an entity
        }
        memcpy(out + length, as, more);
        length += more;
    }
    out[length] = '\0';
}

size_t aka_wifi_page_choice(const char *ssid, char *out, size_t size)
{
    char name[AKA_WIFI_HTML_BYTES];
    aka_wifi_html_escape(ssid, name, sizeof(name));
    const int length = snprintf(
        out, size, "<label><input type=\"radio\" name=\"ssid\" value=\"%s\"> %s</label>\n", name,
        name);
    return length > 0 && (size_t)length < size ? (size_t)length : 0;
}
