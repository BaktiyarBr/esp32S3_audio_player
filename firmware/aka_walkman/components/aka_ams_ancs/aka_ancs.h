// Apple Notification Center Service: the notification source, the requests for
// attributes and the answers on the data source. Plain C without NimBLE, tested
// on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_ANCS_APP_ID_BYTES 64   // with the terminator
#define AKA_ANCS_APP_NAME_BYTES 48 // with the terminator
#define AKA_ANCS_TITLE_BYTES 64    // with the terminator
#define AKA_ANCS_MESSAGE_BYTES 192 // with the terminator
#define AKA_ANCS_REQUEST_BYTES (AKA_ANCS_APP_ID_BYTES + 3)
#define AKA_ANCS_RESPONSE_BYTES 512

typedef enum {
    AKA_ANCS_OTHER,
    AKA_ANCS_INCOMING_CALL,
    AKA_ANCS_MISSED_CALL,
    AKA_ANCS_VOICEMAIL,
    AKA_ANCS_SOCIAL, // messages
    AKA_ANCS_SCHEDULE,
    AKA_ANCS_EMAIL,
} aka_ancs_category_t; // more exist: news, health, ...

// What the user switches on and off.
typedef enum {
    AKA_ANCS_GROUP_CALLS,
    AKA_ANCS_GROUP_MESSAGES,
    AKA_ANCS_GROUP_EMAIL,
    AKA_ANCS_GROUP_OTHER,
    AKA_ANCS_GROUP_COUNT,
} aka_ancs_group_t;

typedef struct {
    uint32_t uid;
    uint8_t category;
    bool added;       // else changed or removed
    bool silent;      // delivered without a sound
    bool preexisting; // was there before we subscribed
} aka_ancs_event_t;

bool aka_ancs_parse_source(const uint8_t *data, size_t length, aka_ancs_event_t *out);
aka_ancs_group_t aka_ancs_group(uint8_t category);
// Whether this event is worth a notice: new, and not a quiet one.
bool aka_ancs_wanted(const aka_ancs_event_t *event);

// The requests for the control point; their length, 0 if `size` is too small.
size_t aka_ancs_request_notification(uint32_t uid, uint8_t *out, size_t size);
size_t aka_ancs_request_app(const char *app_id, uint8_t *out, size_t size);

typedef struct {
    char app_id[AKA_ANCS_APP_ID_BYTES];
    char title[AKA_ANCS_TITLE_BYTES];
    char message[AKA_ANCS_MESSAGE_BYTES];
} aka_ancs_notification_t;

typedef enum {
    AKA_ANCS_MORE, // the answer goes on in the next packet
    AKA_ANCS_DONE,
    AKA_ANCS_BAD, // not the answer asked for, or too long
} aka_ancs_result_t;

// An answer, gathered from as many data source packets as it takes.
typedef struct {
    size_t length;
    uint8_t data[AKA_ANCS_RESPONSE_BYTES];
} aka_ancs_response_t;

void aka_ancs_response_reset(aka_ancs_response_t *response);
// Appends a packet; false if it does not fit.
bool aka_ancs_response_add(aka_ancs_response_t *response, const uint8_t *data, size_t length);
aka_ancs_result_t aka_ancs_parse_notification(const aka_ancs_response_t *response, uint32_t uid,
                                              aka_ancs_notification_t *out);
aka_ancs_result_t aka_ancs_parse_app(const aka_ancs_response_t *response, const char *app_id,
                                     char name[AKA_ANCS_APP_NAME_BYTES]);
