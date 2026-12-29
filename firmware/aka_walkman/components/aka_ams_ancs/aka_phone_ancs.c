// Notifications: asks for the text of each new one, then for the app's name,
// one at a time, and hands them to the screen. The texts are private: they are
// logged only with CONFIG_AKA_ANCS_LOG_TEXT, which is off by default.
#include <stdio.h>
#include <string.h>

#include "aka_phone_alert.h"
#include "aka_phone_priv.h"
#include "aka_settings.h"
#include "esp_log.h"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

static const char *TAG = "ancs";

static const uint8_t NOTIFY_ON[] = {1, 0};
static const char *const GROUP_SETTINGS[AKA_ANCS_GROUP_COUNT] = {
    [AKA_ANCS_GROUP_CALLS] = "ntf_calls",
    [AKA_ANCS_GROUP_MESSAGES] = "ntf_msgs",
    [AKA_ANCS_GROUP_EMAIL] = "ntf_mail",
    [AKA_ANCS_GROUP_OTHER] = "ntf_other",
};

static bool switched_on(uint8_t category)
{
    int32_t on = 0;
    return aka_settings_get_int(GROUP_SETTINGS[aka_ancs_group(category)], &on) == ESP_OK && on != 0;
}

static const char *heading_start(uint8_t category)
{
    switch (category) {
    case AKA_ANCS_INCOMING_CALL: return "call from ";
    case AKA_ANCS_MISSED_CALL: return "missed call: ";
    case AKA_ANCS_VOICEMAIL: return "voicemail: ";
    default: return "";
    }
}

static void show(const aka_phone_notify_t *notify, const char *app)
{
    const uint8_t category = notify->current.category;
    const bool call = aka_ancs_group(category) == AKA_ANCS_GROUP_CALLS;
    char heading[AKA_PHONE_ALERT_HEADING_BYTES];
    snprintf(heading, sizeof(heading), "%s%s", heading_start(category), notify->notification.title);
#if CONFIG_AKA_ANCS_LOG_TEXT
    ESP_LOGI(TAG, "%s", heading);
#else
    ESP_LOGI(TAG, "notice category=%u", (unsigned)category);
#endif
    // A call's message only says that there is a call.
    aka_phone_alert_show(app, heading, call ? "" : notify->notification.message,
                         category == AKA_ANCS_INCOMING_CALL);
}

static void ask(aka_phone_t *phone, aka_phone_ask_t what, const uint8_t *request, size_t length)
{
    aka_phone_notify_t *notify = &phone->notify;
    aka_ancs_response_reset(&notify->response);
    const uint16_t control = phone->gatt.chr[AKA_PHONE_ANCS_CONTROL].value;
    if (length == 0 || !aka_phone_gatt_write(control, AKA_PHONE_WRITE_REQUEST, request, length)) {
        ESP_LOGW(TAG, "request not sent");
        notify->asking = AKA_PHONE_ASK_NOTHING;
        aka_phone_link_deadline(false);
        return;
    }
    notify->asking = what;
    aka_phone_link_deadline(true);
}

// Asks about the oldest one that waits, if nothing is being asked.
static void next(aka_phone_t *phone)
{
    aka_phone_notify_t *notify = &phone->notify;
    if (notify->asking != AKA_PHONE_ASK_NOTHING || notify->count == 0) {
        return;
    }
    notify->current = notify->waiting[0];
    notify->count--;
    memmove(notify->waiting, notify->waiting + 1,
            (size_t)notify->count * sizeof(notify->waiting[0]));
    uint8_t request[AKA_ANCS_REQUEST_BYTES];
    const size_t length = aka_ancs_request_notification(notify->current.uid, request,
                                                        sizeof(request));
    ask(phone, AKA_PHONE_ASK_NOTIFICATION, request, length);
}

static void finished(aka_phone_t *phone)
{
    phone->notify.asking = AKA_PHONE_ASK_NOTHING;
    aka_phone_link_deadline(false);
    next(phone);
}

// A ringing phone does not wait behind messages; when full the oldest is lost.
static void queue(aka_phone_notify_t *notify, const aka_ancs_event_t *event)
{
    if (notify->count == AKA_PHONE_WAITING_MAX) {
        notify->count--;
        memmove(notify->waiting, notify->waiting + 1,
                (size_t)notify->count * sizeof(notify->waiting[0]));
    }
    int at = notify->count;
    if (event->category == AKA_ANCS_INCOMING_CALL) {
        memmove(notify->waiting + 1, notify->waiting,
                (size_t)notify->count * sizeof(notify->waiting[0]));
        at = 0;
    }
    notify->waiting[at] = *event;
    notify->count++;
}

static const aka_phone_app_t *known_app(const aka_phone_notify_t *notify, const char *id)
{
    for (int i = 0; i < AKA_PHONE_APPS; i++) {
        if (notify->apps[i].id[0] != '\0' && strcmp(notify->apps[i].id, id) == 0) {
            return &notify->apps[i];
        }
    }
    return NULL;
}

static void have_notification(aka_phone_t *phone)
{
    aka_phone_notify_t *notify = &phone->notify;
    const aka_phone_app_t *app = known_app(notify, notify->notification.app_id);
    if (app != NULL || notify->notification.app_id[0] == '\0') {
        show(notify, app != NULL ? app->name : "");
        finished(phone);
        return;
    }
    uint8_t request[AKA_ANCS_REQUEST_BYTES];
    const size_t length = aka_ancs_request_app(notify->notification.app_id, request,
                                               sizeof(request));
    ask(phone, AKA_PHONE_ASK_APP, request, length);
    if (notify->asking == AKA_PHONE_ASK_NOTHING) {
        show(notify, ""); // without the app's name rather than not at all
        next(phone);
    }
}

static void answered(aka_phone_t *phone)
{
    aka_phone_notify_t *notify = &phone->notify;
    if (notify->asking == AKA_PHONE_ASK_NOTIFICATION) {
        const aka_ancs_result_t result = aka_ancs_parse_notification(
            &notify->response, notify->current.uid, &notify->notification);
        if (result == AKA_ANCS_DONE) {
            have_notification(phone);
        } else if (result == AKA_ANCS_BAD) {
            aka_phone_ancs_failed(phone);
        }
        return;
    }
    char name[AKA_ANCS_APP_NAME_BYTES];
    const aka_ancs_result_t result = aka_ancs_parse_app(&notify->response,
                                                        notify->notification.app_id, name);
    if (result == AKA_ANCS_DONE) {
        aka_phone_app_t *app = &notify->apps[notify->next_app];
        notify->next_app = (notify->next_app + 1) % AKA_PHONE_APPS;
        snprintf(app->id, sizeof(app->id), "%s", notify->notification.app_id);
        snprintf(app->name, sizeof(app->name), "%s", name);
        show(notify, app->name);
        finished(phone);
    } else if (result == AKA_ANCS_BAD) {
        aka_phone_ancs_failed(phone);
    }
}

void aka_phone_ancs_failed(aka_phone_t *phone)
{
    aka_phone_notify_t *notify = &phone->notify;
    if (notify->asking == AKA_PHONE_ASK_NOTHING) {
        return;
    }
    ESP_LOGW(TAG, "no answer");
    if (notify->asking == AKA_PHONE_ASK_APP) {
        show(notify, ""); // without the app's name rather than not at all
    }
    finished(phone);
}

void aka_phone_ancs_start(aka_phone_t *phone)
{
    const aka_phone_chr_t *source = &phone->gatt.chr[AKA_PHONE_ANCS_SOURCE];
    const aka_phone_chr_t *data = &phone->gatt.chr[AKA_PHONE_ANCS_DATA];
    if (source->config == 0 || data->config == 0
        || phone->gatt.chr[AKA_PHONE_ANCS_CONTROL].value == 0) {
        ESP_LOGI(TAG, "not offered");
        return;
    }
    // The answers first, so that none is missed.
    if (!aka_phone_gatt_write(data->config, AKA_PHONE_WRITE_SUBSCRIBE, NOTIFY_ON, sizeof(NOTIFY_ON))
        || !aka_phone_gatt_write(source->config, AKA_PHONE_WRITE_SUBSCRIBE, NOTIFY_ON,
                                 sizeof(NOTIFY_ON))) {
        ESP_LOGW(TAG, "subscribe: queue full");
        return;
    }
    ESP_LOGI(TAG, "subscribing");
}

void aka_phone_ancs_notified(aka_phone_t *phone, uint16_t handle, const uint8_t *data,
                             size_t length)
{
    aka_phone_notify_t *notify = &phone->notify;
    if (handle == phone->gatt.chr[AKA_PHONE_ANCS_SOURCE].value) {
        aka_ancs_event_t event;
        if (aka_ancs_parse_source(data, length, &event) && aka_ancs_wanted(&event)
            && switched_on(event.category)) {
            queue(notify, &event);
            next(phone);
        }
    } else if (handle == phone->gatt.chr[AKA_PHONE_ANCS_DATA].value
               && notify->asking != AKA_PHONE_ASK_NOTHING) {
        if (aka_ancs_response_add(&notify->response, data, length)) {
            answered(phone);
        } else {
            aka_phone_ancs_failed(phone);
        }
    }
}
