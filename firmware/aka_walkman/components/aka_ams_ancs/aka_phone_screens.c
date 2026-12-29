// "phone_alert", a notice from the iPhone, and "phone", the main menu's entry,
// which hands the now-playing screen and the keys to the phone. Plain C, tested
// on the host.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "aka_look.h"
#include "aka_phone_alert.h"
#include "aka_phone_priv.h"
#include "aka_ui.h"
#include "esp_log.h"

#define ALERT_SCREEN "phone_alert"
#define NOW_SCREEN "now"
#define MENU_ORDER 65
// The heading, " - " and the body.
#define TEXT_BYTES (AKA_PHONE_ALERT_HEADING_BYTES + AKA_PHONE_ALERT_BODY_BYTES + 3)

static const char *TAG = "ams";

typedef struct {
    char app[AKA_PHONE_ALERT_APP_BYTES];
    char heading[AKA_PHONE_ALERT_HEADING_BYTES];
    char body[AKA_PHONE_ALERT_BODY_BYTES];
} texts_t;

// Made with the first notice and kept, in PSRAM.
typedef struct {
    texts_t pending;  // behind the port's lock
    texts_t deferred; // behind the lock: follows the urgent one that is up
    texts_t shown;    // the UI task's: too large for its stack
    char text[TEXT_BYTES];   // the UI task's
} store_t;

static store_t *store;

// Behind the port's lock.
static uint32_t version; // of `pending`
static bool urgent_now;  // of `pending`
static bool has_deferred;
static bool visible;   // the screen is the one on top
static bool requested; // asked for and not there yet
static bool expired;

// The UI task's.
static uint32_t shown_version;

// No formatted printing here: the lock keeps interrupts off.
static void copy(texts_t *out, const char *app, const char *heading, const char *body)
{
    strlcpy(out->app, app, sizeof(out->app));
    strlcpy(out->heading, heading, sizeof(out->heading));
    strlcpy(out->body, body, sizeof(out->body));
}

// Starts the time and brings the screen up, or draws it again.
static void bring_up(bool there)
{
    aka_phone_alert_port_start(AKA_PHONE_ALERT_MS);
    if (there) {
        aka_ui_redraw();
        return;
    }
    const esp_err_t err = aka_ui_push(ALERT_SCREEN);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "notice not shown rc=%s", esp_err_to_name(err));
    }
}

void aka_phone_alert_show(const char *app, const char *heading, const char *body, bool urgent)
{
    if (store == NULL) { // only the first notices can get here at once
        store_t *made = aka_phone_alert_port_alloc(sizeof(*made));
        if (made == NULL) {
            ESP_LOGW(TAG, "notice not shown: no memory");
            return;
        }
        store = made;
    }
    aka_phone_alert_port_lock();
    const bool there = visible || requested;
    if (!urgent && urgent_now && there && !expired) {
        copy(&store->deferred, app, heading, body);
        has_deferred = true;
        aka_phone_alert_port_unlock();
        return;
    }
    copy(&store->pending, app, heading, body);
    urgent_now = urgent;
    has_deferred = has_deferred && urgent; // a newer message replaces it
    version++;
    expired = false;
    requested = !visible; // only until the screen is there
    aka_phone_alert_port_unlock();
    bring_up(there);
}

void aka_phone_alert_expired(void)
{
    aka_phone_alert_port_lock();
    const bool follows = has_deferred;
    const bool there = visible || requested;
    if (follows) {
        store->pending = store->deferred;
        has_deferred = false;
        version++;
    }
    urgent_now = false;
    expired = !follows;
    requested = follows && !visible;
    const bool on_top = visible;
    aka_phone_alert_port_unlock();
    if (follows) {
        bring_up(there);
    } else if (on_top) {
        (void)aka_ui_pop(); // a lost one is logged by the UI
    }
}

static void alert_enter(void)
{
    aka_phone_alert_port_lock();
    visible = true;
    requested = false;
    const bool stale = expired;
    shown_version = version - 1; // take the texts again
    aka_phone_alert_port_unlock();
    if (stale) { // it was under another screen until its time was up
        (void)aka_ui_pop();
    }
}

static void alert_leave(void)
{
    aka_phone_alert_port_lock();
    visible = false;
    aka_phone_alert_port_unlock();
}

// Any key closes it. Back (MX4) is left to the UI, which goes one screen back.
static bool alert_event(const aka_event_key_t *key)
{
    if (key->key == AKA_KEY_MX4) {
        return false;
    }
    if (key->action == AKA_KEY_PRESS || key->action == AKA_KEY_PUSH
        || key->action == AKA_KEY_ROTATE) {
        (void)aka_ui_pop();
    }
    return true;
}

// `text` with every control character, such as a line break, as a space.
static void flatten(char *text)
{
    for (char *at = text; *at != '\0'; at++) {
        *at = (unsigned char)*at < ' ' ? ' ' : *at;
    }
}

// The app is the title, so that it shows at once. The heading comes first in the
// text: who it is from can be read before anything has scrolled.
static void show_message(const texts_t *shown, char *text, size_t size)
{
    const bool both = shown->heading[0] != '\0' && shown->body[0] != '\0';
    snprintf(text, size, "%s%s%s", shown->heading, both ? " - " : "", shown->body);
    flatten(text);
    aka_look_notice(AKA_LOOK_ICON_PHONE, shown->app[0] != '\0' ? shown->app : "Phone", text);
}

static void alert_draw(void)
{
    if (store == NULL) {
        return; // no notice yet
    }
    texts_t *shown = &store->shown;
    aka_phone_alert_port_lock();
    if (shown_version != version) {
        *shown = store->pending;
        shown_version = version;
    }
    aka_phone_alert_port_unlock();
    show_message(shown, store->text, sizeof(store->text));
}

static void phone_enter(void)
{
    if (!aka_phone_enabled()) {
        return; // says so
    }
    esp_err_t err = aka_phone_show();
    if (err == ESP_OK) {
        err = aka_ui_show(NOW_SCREEN);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "phone not shown rc=%s", esp_err_to_name(err));
    }
}

static void phone_draw(void)
{
    aka_look_notice(AKA_LOOK_ICON_PHONE, "Phone", "Phone is off");
}

static const aka_screen_ops_t ALERT_OPS = {
    .on_enter = alert_enter, .on_leave = alert_leave, .on_event = alert_event, .draw = alert_draw};
static const aka_screen_ops_t PHONE_OPS = {.on_enter = phone_enter, .draw = phone_draw};

AKA_SCREEN(phone_alert, ALERT_OPS);
AKA_SCREEN(phone, PHONE_OPS);
AKA_MENU_ITEM("Phone", phone, MENU_ORDER);
_Static_assert(sizeof(ALERT_SCREEN) == sizeof("phone_alert"), "the screen's name");
