// See aka_dlna_service.h. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_dlna_gena.h"
#include "aka_dlna_server.h"
#include "aka_dlna_service.h"
#include "esp_log.h"

#define TAG "dlna"
#define XML_TYPE "text/xml; charset=\"utf-8\""
#define PENDING_MAX 4
// Music counts as heard while its position moved this recently.
#define HEARD_MS 1000
#define PENDING_REPLY_MAX 512 // a PlayResponse or a SeekResponse

// A request whose reply waits for the player task.
typedef struct {
    unsigned wait; // 0: the place is free
    unsigned play_id;
    aka_dlna_do_t act;
    char document[PENDING_REPLY_MAX];
} pending_t;

typedef struct {
    bool used;
    unsigned token;
    int index;
    char sid[AKA_DLNA_SID_MAX];
} notify_t;

struct aka_dlna {
    aka_dlna_config_t config;
    aka_dlna_ports_t ports;
    aka_dlna_server_t *server;
    char name[AKA_DLNA_NAME_MAX];
    char host[24]; // "a.b.c.d:port", what a request's Host must say
    aka_dlna_av_t av;
    aka_dlna_gena_t gena;
    pending_t pending[PENDING_MAX];
    notify_t notifies[AKA_DLNA_SERVER_SENDS];
    unsigned serial; // of waits and of notifies
    int told_volume; // what the subscribers were last told
    bool told_muted;
    uint32_t notified_ms;
    uint32_t moved_ms; // when the position last went on
    bool moving;
    aka_dlna_job_t job;                    // being put together
    char document[AKA_DLNA_REPLY_MAX];     // a SOAP reply or an event
    char message[AKA_DLNA_REPLY_BYTES];    // head and document
};

// The next number that is not 0.
static unsigned next_serial(aka_dlna_t *dlna)
{
    dlna->serial = dlna->serial + 1 != 0 ? dlna->serial + 1 : 1;
    return dlna->serial;
}

// Head and body as one message. 0 if they do not fit.
static size_t message(char *out, size_t size, int status, const char *type, const char *body,
                      size_t len, bool headers_only)
{
    const size_t head = aka_dlna_reply_head(out, size, status, type, len,
                                            status == 200 ? "EXT:\r\n" : NULL);
    if (head == 0 || (!headers_only && head + len > size)) {
        return 0;
    }
    if (headers_only) {
        return head;
    }
    memcpy(out + head, body, len);
    return head + len;
}

static size_t plain(char *out, size_t size, int status)
{
    return message(out, size, status, "text/plain", "", 0, false);
}

// ---------------- jobs ----------------

static bool send_job(aka_dlna_t *dlna, aka_dlna_do_t act)
{
    const aka_dlna_av_t *av = &dlna->av;
    aka_dlna_job_t *job = &dlna->job;
    *job = (aka_dlna_job_t){.act = act,
                            .play_id = av->play_id,
                            .seek_ms = av->seek_ms,
                            .duration_ms = av->meta_duration_ms};
    memcpy(job->uri, av->uri, sizeof(job->uri));
    memcpy(job->mime, av->mime, sizeof(job->mime));
    memcpy(job->title, av->title, sizeof(job->title));
    memcpy(job->artist, av->artist, sizeof(job->artist));
    memcpy(job->album, av->album, sizeof(job->album));
    return dlna->ports.job(dlna->ports.ctx, job);
}

static void answer(aka_dlna_t *dlna, pending_t *pending, int code)
{
    if (dlna->server == NULL) {
        pending->wait = 0;
        return;
    }
    const char *document = pending->document;
    if (code != 0) {
        (void)aka_dlna_av_fault(code, dlna->document, sizeof(dlna->document));
        document = dlna->document;
    }
    const size_t len = message(dlna->message, sizeof(dlna->message), code == 0 ? 200 : 500,
                               XML_TYPE, document, strlen(document), false);
    aka_dlna_server_reply(dlna->server, pending->wait, dlna->message, len);
    pending->wait = 0;
}

static void answer_for(aka_dlna_t *dlna, aka_dlna_do_t act, unsigned play_id, int code)
{
    for (size_t i = 0; i < PENDING_MAX; i++) {
        pending_t *pending = &dlna->pending[i];
        if (pending->wait != 0 && pending->act == act && pending->play_id == play_id) {
            answer(dlna, pending, code);
            return; // in the order they came
        }
    }
}

static pending_t *free_pending(aka_dlna_t *dlna)
{
    for (size_t i = 0; i < PENDING_MAX; i++) {
        if (dlna->pending[i].wait == 0) {
            return &dlna->pending[i];
        }
    }
    return NULL;
}

// ---------------- requests ----------------

static size_t get(aka_dlna_t *dlna, const aka_dlna_request_t *request, char *out, size_t size)
{
    const bool head_only = request->method == AKA_DLNA_HEAD;
    if (strcmp(request->path, AKA_DLNA_DESC_PATH) == 0) {
        const size_t len = aka_dlna_device_xml(dlna->document, AKA_DLNA_DEVICE_BYTES, dlna->name,
                                               dlna->config.udn);
        return message(out, size, 200, XML_TYPE, dlna->document, len, head_only);
    }
    for (aka_dlna_service_t s = 0; s < AKA_DLNA_SERVICES; s++) {
        if (strcmp(request->path, aka_dlna_scpd_path(s)) == 0) {
            const char *scpd = aka_dlna_scpd(s);
            return message(out, size, 200, XML_TYPE, scpd, strlen(scpd), head_only);
        }
    }
    return plain(out, size, 404);
}

static size_t subscribe(aka_dlna_t *dlna, const aka_dlna_request_t *request,
                        const unsigned char peer[4], char *out, size_t size)
{
    for (aka_dlna_service_t s = 0; s < AKA_DLNA_SERVICES; s++) {
        if (strcmp(request->path, aka_dlna_event_path(s)) != 0) {
            continue;
        }
        if (request->method == AKA_DLNA_UNSUBSCRIBE) {
            return plain(out, size, aka_dlna_gena_unsubscribe(&dlna->gena, s, request, peer));
        }
        char extra[128] = "";
        const int status = aka_dlna_gena_subscribe(&dlna->gena, s, request, peer,
                                                   dlna->config.now_ms(), dlna->config.random(),
                                                   extra, sizeof(extra));
        if (status != 200) {
            return plain(out, size, status);
        }
        return aka_dlna_reply_head(out, size, 200, "text/plain", 0, extra);
    }
    return plain(out, size, 404);
}

static void carry_out(aka_dlna_t *dlna, aka_dlna_do_t act)
{
    if (act != AKA_DLNA_DO_NOTHING && !send_job(dlna, act)) {
        ESP_LOGE(TAG, "player busy");
    }
}

static size_t control(aka_dlna_t *dlna, aka_dlna_service_t service,
                      const aka_dlna_request_t *request, const char *body, char *out, size_t size,
                      unsigned *wait)
{
    aka_dlna_av_t *av = &dlna->av;
    aka_dlna_todo_t todo;
    const aka_xml_span_t span = {.at = body, .len = request->body_len};
    int status = aka_dlna_av_action(av, service, request->soap_action, span,
                                    dlna->ports.volume(dlna->ports.ctx), dlna->config.now_ms(),
                                    dlna->document, &todo);
    if (status != 200 && strstr(dlna->document, "<errorCode>714<") != NULL) {
        ESP_LOGW(TAG, "unsupported");
    }
    pending_t *pending = todo.later ? free_pending(dlna) : NULL;
    const bool waits = pending != NULL && strlen(dlna->document) < sizeof(pending->document);
    if (waits && send_job(dlna, todo.act)) {
        *wait = next_serial(dlna);
        *pending = (pending_t){.wait = *wait, .play_id = av->play_id, .act = todo.act};
        memcpy(pending->document, dlna->document, strlen(dlna->document) + 1);
        return 0;
    }
    if (todo.later) { // it cannot be done now
        if (todo.act == AKA_DLNA_DO_OPEN) {
            (void)aka_dlna_av_opened(av, av->play_id, AKA_DLNA_ERR_FAILED, 0);
        }
        status = aka_dlna_av_fault(AKA_DLNA_ERR_FAILED, dlna->document, sizeof(dlna->document));
    } else {
        carry_out(dlna, todo.act);
    }
    return message(out, size, status, XML_TYPE, dlna->document, strlen(dlna->document), false);
}

// A web page in a browser on the same network must not be able to use the
// player: it would come with the name it was loaded under, not the address.
static bool for_us(const aka_dlna_t *dlna, const char *host)
{
    const size_t address = strcspn(dlna->host, ":");
    return strcmp(host, dlna->host) == 0
           || (strlen(host) == address && memcmp(host, dlna->host, address) == 0);
}

static size_t on_request(void *ctx, const aka_dlna_request_t *request, const char *body,
                         const unsigned char peer[4], char *out, size_t size, unsigned *wait)
{
    aka_dlna_t *dlna = ctx;
    if (!for_us(dlna, request->host)) {
        return plain(out, size, 403);
    }
    switch (request->method) {
    case AKA_DLNA_GET:
    case AKA_DLNA_HEAD: return get(dlna, request, out, size);
    case AKA_DLNA_SUBSCRIBE:
    case AKA_DLNA_UNSUBSCRIBE: return subscribe(dlna, request, peer, out, size);
    case AKA_DLNA_POST:
        for (aka_dlna_service_t s = 0; s < AKA_DLNA_SERVICES; s++) {
            if (strcmp(request->path, aka_dlna_control_path(s)) == 0) {
                return control(dlna, s, request, body, out, size, wait);
            }
        }
        return plain(out, size, 404);
    }
    return plain(out, size, 405);
}

// ---------------- events ----------------

static void on_sent(void *ctx, unsigned token, bool delivered)
{
    aka_dlna_t *dlna = ctx;
    for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS; i++) {
        notify_t *notify = &dlna->notifies[i];
        if (notify->used && notify->token == token) {
            aka_dlna_gena_done(&dlna->gena, notify->index, notify->sid, delivered);
            notify->used = false;
        }
    }
}

static notify_t *free_notify(aka_dlna_t *dlna)
{
    for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS; i++) {
        if (!dlna->notifies[i].used) {
            return &dlna->notifies[i];
        }
    }
    return NULL;
}

// One NOTIFY for the subscriber in place `index`.
static void notify(aka_dlna_t *dlna, int index, notify_t *slot)
{
    const aka_dlna_sub_t *sub = &dlna->gena.subs[index];
    const size_t body = aka_dlna_av_event(&dlna->av, sub->service,
                                          dlna->ports.volume(dlna->ports.ctx), dlna->document,
                                          sizeof(dlna->document));
    const size_t len = aka_dlna_gena_notify(&dlna->gena, index, dlna->document, body, dlna->message,
                                            sizeof(dlna->message));
    if (len == 0) {
        return;
    }
    *slot = (notify_t){.used = true, .token = next_serial(dlna), .index = index};
    memcpy(slot->sid, sub->sid, sizeof(slot->sid));
    if (!aka_dlna_server_send(dlna->server, sub->ip, sub->port, dlna->message, len, slot->token)) {
        on_sent(dlna, slot->token, false);
    }
}

static void tell(aka_dlna_t *dlna, uint32_t now)
{
    if (dlna->server == NULL) {
        return;
    }
    if (now - dlna->notified_ms >= AKA_DLNA_NOTIFY_GAP_MS && dlna->av.news != 0) {
        for (aka_dlna_service_t s = 0; s < AKA_DLNA_SERVICES; s++) {
            if ((dlna->av.news & (1u << s)) != 0) {
                aka_dlna_gena_changed(&dlna->gena, s);
            }
        }
        dlna->av.news = 0;
        dlna->notified_ms = now;
    }
    notify_t *slot = NULL;
    while ((slot = free_notify(dlna)) != NULL && aka_dlna_server_can_send(dlna->server)) {
        const int index = aka_dlna_gena_next(&dlna->gena, now);
        if (index < 0) {
            return;
        }
        notify(dlna, index, slot);
    }
}

// ---------------- the volume and the place ----------------

static void follow_position(aka_dlna_t *dlna, uint32_t now)
{
    uint32_t position = 0;
    uint32_t duration = 0;
    const bool there = dlna->av.state == AKA_DLNA_PLAYING || dlna->av.state == AKA_DLNA_PAUSED;
    if (!there || !dlna->ports.position(dlna->ports.ctx, &position, &duration)) {
        dlna->moving = false;
        return;
    }
    if (position != dlna->av.position_ms) {
        dlna->moving = true;
        dlna->moved_ms = now;
    } else if (now - dlna->moved_ms >= HEARD_MS) {
        dlna->moving = false; // paused, starved or held by the headphones
    }
    aka_dlna_av_position(&dlna->av, position, duration);
}

static void follow_volume(aka_dlna_t *dlna, uint32_t now)
{
    int now_volume = dlna->ports.volume(dlna->ports.ctx);
    int next = -1;
    dlna->av.volume = aka_dlna_volume_step(dlna->av.volume, now_volume, now,
                                           dlna->av.state == AKA_DLNA_PLAYING && dlna->moving,
                                           &next);
    if (next >= 0) {
        dlna->ports.set_volume(dlna->ports.ctx, next);
        now_volume = dlna->ports.volume(dlna->ports.ctx); // it may allow less
        dlna->av.volume.seen = now_volume;
    }
    const int told = aka_dlna_volume_report(dlna->av.volume, now_volume);
    const bool muted = aka_dlna_volume_muted(dlna->av.volume, now_volume);
    if (told != dlna->told_volume || muted != dlna->told_muted) {
        dlna->told_volume = told;
        dlna->told_muted = muted;
        aka_dlna_av_volume_news(&dlna->av);
    }
}

void aka_dlna_step(aka_dlna_t *dlna, uint32_t wait_ms)
{
    if (dlna->server != NULL) {
        aka_dlna_server_step(dlna->server, wait_ms);
    }
    const uint32_t now = dlna->config.now_ms();
    follow_position(dlna, now);
    follow_volume(dlna, now);
    // A Play or Seek that something newer has overtaken is answered as done.
    for (size_t i = 0; i < PENDING_MAX && dlna->server != NULL; i++) {
        if (dlna->pending[i].wait != 0 && dlna->pending[i].play_id != dlna->av.play_id) {
            answer(dlna, &dlna->pending[i], 0);
        }
    }
    tell(dlna, now);
}

// ---------------- what the player task says ----------------

void aka_dlna_opened(aka_dlna_t *dlna, unsigned play_id, int code, uint32_t duration_ms)
{
    if (!aka_dlna_av_opened(&dlna->av, play_id, code, duration_ms)) {
        return; // overtaken: step() answers
    }
    if (code == 0) { // the guard counts from the first sound
        dlna->av.volume = aka_dlna_volume_guard(dlna->av.volume, dlna->config.now_ms());
    }
    answer_for(dlna, AKA_DLNA_DO_OPEN, play_id, code);
}

void aka_dlna_sought(aka_dlna_t *dlna, unsigned play_id, int code)
{
    answer_for(dlna, AKA_DLNA_DO_SEEK, play_id, code);
}

void aka_dlna_give_back(aka_dlna_t *dlna)
{
    const int now = dlna->ports.volume(dlna->ports.ctx);
    const int back = aka_dlna_volume_leave(dlna->av.volume, now);
    if (back >= 0) {
        dlna->ports.set_volume(dlna->ports.ctx, back);
    }
    dlna->av.volume = aka_dlna_volume_start(dlna->ports.volume(dlna->ports.ctx));
}

void aka_dlna_closed(aka_dlna_t *dlna, unsigned play_id)
{
    aka_dlna_av_closed(&dlna->av, play_id);
}

void aka_dlna_paused(aka_dlna_t *dlna, bool paused)
{
    aka_dlna_av_paused(&dlna->av, paused);
}

aka_dlna_state_t aka_dlna_state(const aka_dlna_t *dlna)
{
    return dlna->av.state;
}

uint16_t aka_dlna_port(const aka_dlna_t *dlna)
{
    return dlna->server != NULL ? aka_dlna_server_port(dlna->server) : 0;
}

// ---------------- open and close ----------------

// The connections of an old server are gone, and with them what waited on them.
static void forget_connections(aka_dlna_t *dlna)
{
    memset(dlna->pending, 0, sizeof(dlna->pending));
    memset(dlna->notifies, 0, sizeof(dlna->notifies));
    for (size_t i = 0; i < AKA_DLNA_SUBS_MAX; i++) {
        dlna->gena.subs[i].busy = false;
    }
}

bool aka_dlna_network(aka_dlna_t *dlna, uint32_t address, uint32_t netmask)
{
    aka_dlna_server_close(dlna->server);
    forget_connections(dlna);
    dlna->config.address = address;
    dlna->config.netmask = netmask;
    const aka_dlna_config_t *config = &dlna->config;
    const aka_dlna_server_config_t server = {.address = config->address,
                                             .netmask = config->netmask,
                                             .port = config->port,
                                             .udn = config->udn,
                                             .alloc = config->alloc,
                                             .release = config->release,
                                             .now_ms = config->now_ms,
                                             .random = config->random};
    const aka_dlna_handler_t handler = {.ctx = dlna, .request = on_request, .sent = on_sent};
    dlna->server = aka_dlna_server_open(&server, &handler);
    if (dlna->server == NULL) {
        return false;
    }
    unsigned char ip[4];
    memcpy(ip, &config->address, sizeof(ip));
    snprintf(dlna->host, sizeof(dlna->host), "%u.%u.%u.%u:%u", ip[0], ip[1], ip[2], ip[3],
             (unsigned)aka_dlna_server_port(dlna->server));
    return true;
}

aka_dlna_t *aka_dlna_open(const aka_dlna_config_t *config, const aka_dlna_ports_t *ports)
{
    aka_dlna_t *dlna = config->alloc(sizeof(*dlna));
    if (dlna == NULL) {
        return NULL;
    }
    memset(dlna, 0, sizeof(*dlna));
    dlna->config = *config;
    dlna->ports = *ports;
    snprintf(dlna->name, sizeof(dlna->name), "%s", config->name);
    if (!aka_dlna_network(dlna, config->address, config->netmask)) {
        config->release(dlna);
        return NULL;
    }
    aka_dlna_av_init(&dlna->av, ports->volume(ports->ctx));
    dlna->told_volume = ports->volume(ports->ctx);
    return dlna;
}

void aka_dlna_close(aka_dlna_t *dlna)
{
    if (dlna == NULL) {
        return;
    }
    aka_dlna_give_back(dlna);
    aka_dlna_server_close(dlna->server);
    dlna->config.release(dlna);
}
