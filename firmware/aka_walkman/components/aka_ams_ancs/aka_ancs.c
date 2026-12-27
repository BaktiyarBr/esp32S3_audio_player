// The Apple Notification Center Service's packets. The notification source
// sends 8 bytes per event; attributes are asked for on the control point and
// answered on the data source, split into as many packets as they need.
#include <string.h>

#include "aka_ams.h" // aka_utf8_trim
#include "aka_ancs.h"

#define SOURCE_BYTES 8
#define EVENT_ADDED 0
#define FLAG_SILENT 0x01
#define FLAG_PREEXISTING 0x04

#define COMMAND_NOTIFICATION 0
#define COMMAND_APP 1
#define UID_BYTES 4

#define ATTRIBUTE_APP_ID 0
#define ATTRIBUTE_TITLE 1
#define ATTRIBUTE_MESSAGE 3
#define APP_NAME 0

// iOS cuts to these; one byte less than the buffers hold.
#define TITLE_ASKED (AKA_ANCS_TITLE_BYTES - 1)
#define MESSAGE_ASKED (AKA_ANCS_MESSAGE_BYTES - 1)

static uint32_t read_u32(const uint8_t *at)
{
    return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 |
           (uint32_t)at[3] << 24;
}

static void write_u32(uint8_t *at, uint32_t value)
{
    for (int i = 0; i < UID_BYTES; i++) {
        at[i] = (uint8_t)(value >> (8 * i));
    }
}

bool aka_ancs_parse_source(const uint8_t *data, size_t length, aka_ancs_event_t *out)
{
    if (length != SOURCE_BYTES) {
        return false;
    }
    *out = (aka_ancs_event_t){.added = data[0] == EVENT_ADDED,
                              .silent = (data[1] & FLAG_SILENT) != 0,
                              .preexisting = (data[1] & FLAG_PREEXISTING) != 0,
                              .category = data[2],
                              .uid = read_u32(data + 4)};
    return true;
}

aka_ancs_group_t aka_ancs_group(uint8_t category)
{
    switch (category) {
    case AKA_ANCS_INCOMING_CALL:
    case AKA_ANCS_MISSED_CALL:
    case AKA_ANCS_VOICEMAIL:
        return AKA_ANCS_GROUP_CALLS;
    case AKA_ANCS_SOCIAL:
        return AKA_ANCS_GROUP_MESSAGES;
    case AKA_ANCS_EMAIL:
        return AKA_ANCS_GROUP_EMAIL;
    default:
        return AKA_ANCS_GROUP_OTHER;
    }
}

bool aka_ancs_wanted(const aka_ancs_event_t *event)
{
    // A ringing phone is shown even if the iPhone calls the event quiet.
    return event->added && !event->preexisting &&
           (!event->silent || event->category == AKA_ANCS_INCOMING_CALL);
}

size_t aka_ancs_request_notification(uint32_t uid, uint8_t *out, size_t size)
{
    const uint8_t attributes[] = {ATTRIBUTE_APP_ID,
                                  ATTRIBUTE_TITLE,   TITLE_ASKED, 0,
                                  ATTRIBUTE_MESSAGE, MESSAGE_ASKED, 0};
    const size_t length = 1 + UID_BYTES + sizeof(attributes);
    if (size < length) {
        return 0;
    }
    out[0] = COMMAND_NOTIFICATION;
    write_u32(out + 1, uid);
    memcpy(out + 1 + UID_BYTES, attributes, sizeof(attributes));
    return length;
}

size_t aka_ancs_request_app(const char *app_id, uint8_t *out, size_t size)
{
    const size_t text = strlen(app_id) + 1; // with the terminator
    if (size < text + 2) {
        return 0;
    }
    out[0] = COMMAND_APP;
    memcpy(out + 1, app_id, text);
    out[1 + text] = APP_NAME;
    return text + 2;
}

void aka_ancs_response_reset(aka_ancs_response_t *response)
{
    response->length = 0;
}

bool aka_ancs_response_add(aka_ancs_response_t *response, const uint8_t *data, size_t length)
{
    if (length > sizeof(response->data) - response->length) {
        return false;
    }
    memcpy(response->data + response->length, data, length);
    response->length += length;
    return true;
}

// The attribute at `*at`: an id, a 16 bit length, the text. Advances `*at`.
static aka_ancs_result_t attribute(const aka_ancs_response_t *response, size_t *at,
                                   uint8_t wanted, char *out, size_t size)
{
    if (response->length - *at < 3) {
        return AKA_ANCS_MORE;
    }
    const uint8_t *head = response->data + *at;
    if (head[0] != wanted) {
        return AKA_ANCS_BAD;
    }
    const size_t length = (size_t)head[1] | (size_t)head[2] << 8;
    if (length > sizeof(response->data) - *at - 3) {
        return AKA_ANCS_BAD; // could never arrive
    }
    if (response->length - *at - 3 < length) {
        return AKA_ANCS_MORE;
    }
    const size_t kept = length < size - 1 ? length : size - 1;
    memcpy(out, head + 3, kept);
    out[kept] = '\0';
    aka_utf8_trim(out);
    *at += 3 + length;
    return AKA_ANCS_DONE;
}

aka_ancs_result_t aka_ancs_parse_notification(const aka_ancs_response_t *response, uint32_t uid,
                                              aka_ancs_notification_t *out)
{
    size_t at = 1 + UID_BYTES;
    if (response->length < at) {
        return AKA_ANCS_MORE;
    }
    if (response->data[0] != COMMAND_NOTIFICATION || read_u32(response->data + 1) != uid) {
        return AKA_ANCS_BAD;
    }
    aka_ancs_result_t result =
        attribute(response, &at, ATTRIBUTE_APP_ID, out->app_id, sizeof(out->app_id));
    if (result == AKA_ANCS_DONE) {
        result = attribute(response, &at, ATTRIBUTE_TITLE, out->title, sizeof(out->title));
    }
    if (result == AKA_ANCS_DONE) {
        result = attribute(response, &at, ATTRIBUTE_MESSAGE, out->message,
                           sizeof(out->message));
    }
    return result;
}

aka_ancs_result_t aka_ancs_parse_app(const aka_ancs_response_t *response, const char *app_id,
                                     char name[AKA_ANCS_APP_NAME_BYTES])
{
    const size_t text = strlen(app_id) + 1;
    size_t at = 1 + text;
    if (response->length < at) {
        return AKA_ANCS_MORE;
    }
    if (response->data[0] != COMMAND_APP ||
        memcmp(response->data + 1, app_id, text) != 0) {
        return AKA_ANCS_BAD;
    }
    return attribute(response, &at, APP_NAME, name, AKA_ANCS_APP_NAME_BYTES);
}
