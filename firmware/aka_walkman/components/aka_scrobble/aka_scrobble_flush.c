#include <inttypes.h>
#include <string.h>

#include "aka_scrobble_flush.h"
#include "aka_scrobble_port.h"
#include "esp_log.h"

#define TAG AKA_SCROBBLE_TAG
#define ANSWER_BYTES (32 * 1024) // Last.fm repeats every entry
#define MS_PER_MIN 60000
// Room for what is appended while a pass runs.
#define MARKS (AKA_SCROBBLE_QUEUE_MAX + 512)

static const int BACKOFF_MIN[] = {1, 5, 30};

static int slot(unsigned service)
{
    return service == AKA_SCROBBLE_LB ? 0 : 1;
}

void aka_scrobble_fail(aka_scrobble_state_t *state, unsigned service, int64_t now_ms)
{
    const unsigned steps = sizeof(BACKOFF_MIN) / sizeof(BACKOFF_MIN[0]);
    aka_scrobble_backoff_t *backoff = &state->service[slot(service)];
    const unsigned step = backoff->failures < steps ? backoff->failures : steps - 1;
    backoff->retry_at_ms = now_ms + (int64_t)BACKOFF_MIN[step] * MS_PER_MIN;
    backoff->failures++;
}

unsigned aka_scrobble_ready(const aka_scrobble_state_t *state, unsigned services, int64_t now_ms)
{
    unsigned ready = 0;
    for (unsigned service = AKA_SCROBBLE_LB; service <= AKA_SCROBBLE_LASTFM; service <<= 1) {
        const aka_scrobble_backoff_t *backoff = &state->service[slot(service)];
        if ((services & service) && (backoff->failures == 0 || now_ms >= backoff->retry_at_ms)) {
            ready |= service;
        }
    }
    return ready;
}

bool aka_scrobble_retry_due(const aka_scrobble_state_t *state, unsigned services, int64_t now_ms)
{
    for (unsigned service = AKA_SCROBBLE_LB; service <= AKA_SCROBBLE_LASTFM; service <<= 1) {
        const aka_scrobble_backoff_t *backoff = &state->service[slot(service)];
        if ((services & service) && backoff->failures > 0 && now_ms >= backoff->retry_at_ms) {
            return true;
        }
    }
    return false;
}

void aka_scrobble_forgive(aka_scrobble_state_t *state, unsigned services)
{
    for (unsigned service = AKA_SCROBBLE_LB; service <= AKA_SCROBBLE_LASTFM; service <<= 1) {
        if (services & service) {
            state->service[slot(service)] = (aka_scrobble_backoff_t){0};
        }
    }
}

static void fail_all(aka_scrobble_state_t *state, unsigned services, int64_t now_ms)
{
    for (unsigned service = AKA_SCROBBLE_LB; service <= AKA_SCROBBLE_LASTFM; service <<= 1) {
        if (services & service) {
            aka_scrobble_fail(state, service, now_ms);
        }
    }
}

// ---------------- times ----------------

bool aka_scrobble_stamp(aka_scrobble_entry_t *entry, const aka_scrobble_clock_t *clock)
{
    if (entry->start != 0 || clock->unix_now <= 0) {
        return false;
    }
    if (entry->boot == clock->boot && clock->up_s >= entry->up_s) {
        entry->start = clock->unix_now - (int64_t)(clock->up_s - entry->up_s);
    } else {
        // Recorded before a restart: when it was is lost.
        entry->start = clock->unix_now - (int64_t)entry->played_s;
        entry->time_unknown = true;
    }
    return true;
}

static bool find_unstamped(void *ctx, uint32_t number, const aka_scrobble_entry_t *entry)
{
    (void)number;
    if (entry->start != 0) {
        return true;
    }
    *(bool *)ctx = true;
    return false;
}

static aka_scrobble_edit_t stamp_edit(void *ctx, uint32_t number, aka_scrobble_entry_t *entry)
{
    (void)number;
    return aka_scrobble_stamp(entry, ctx) ? AKA_SCROBBLE_CHANGE : AKA_SCROBBLE_KEEP;
}

esp_err_t aka_scrobble_stamp_queue(aka_scrobble_queue_t *queue, const aka_scrobble_clock_t *clock)
{
    if (clock->unix_now <= 0) {
        return ESP_OK;
    }
    bool unstamped = false;
    aka_scrobble_port_lock();
    esp_err_t err = aka_scrobble_queue_read(queue, 0, find_unstamped, &unstamped);
    if (err == ESP_OK && unstamped) {
        aka_scrobble_clock_t now = *clock;
        err = aka_scrobble_queue_rewrite(queue, stamp_edit, &now);
    }
    aka_scrobble_port_unlock();
    return err;
}

// ---------------- requests ----------------

typedef struct {
    char *body;
    char *scratch;
    char *answer;
} buffers_t;

static void buffers_free(buffers_t *buffers)
{
    aka_scrobble_port_free(buffers->body);
    aka_scrobble_port_free(buffers->scratch);
    aka_scrobble_port_free(buffers->answer);
}

static bool buffers_alloc(buffers_t *buffers)
{
    *buffers = (buffers_t){
        .body = aka_scrobble_port_alloc(AKA_SCROBBLE_BODY_BYTES),
        .scratch = aka_scrobble_port_alloc(AKA_SCROBBLE_BODY_BYTES),
        .answer = aka_scrobble_port_alloc(ANSWER_BYTES),
    };
    if (buffers->body != NULL && buffers->scratch != NULL && buffers->answer != NULL) {
        return true;
    }
    buffers_free(buffers);
    return false;
}

typedef struct {
    aka_scrobble_result_t result;
    int status;
    unsigned ignored;
} reply_t;

static reply_t send(const aka_scrobble_config_t *config, unsigned service,
                    const aka_scrobble_entry_t *entries, size_t count, bool now_playing,
                    const buffers_t *buffers)
{
    const bool lb = service == AKA_SCROBBLE_LB;
    char url[sizeof(config->url) + 32];
    aka_scrobble_url(config, service, url, sizeof(url));
    const size_t length = lb ? aka_scrobble_body_lb(entries, count, now_playing, buffers->body,
                                                    AKA_SCROBBLE_BODY_BYTES)
                             : aka_scrobble_body_lastfm(config, entries, count, now_playing,
                                                        buffers->body, buffers->scratch,
                                                        AKA_SCROBBLE_BODY_BYTES);
    reply_t reply = {.result = AKA_SCROBBLE_RETRY};
    esp_err_t err = ESP_ERR_NO_MEM;
    if (length > 0) {
        const aka_scrobble_request_t request = {
            .url = url,
            .content_type = lb ? "application/json" : "application/x-www-form-urlencoded",
            .token = lb ? config->lb_token : NULL,
            .body = buffers->body,
            .length = length,
        };
        buffers->answer[0] = '\0';
        err = aka_scrobble_port_post(&request, &reply.status, buffers->answer, ANSWER_BYTES);
    }
    if (err == ESP_ERR_NO_MEM) {
        ESP_LOGW(TAG, "low memory, later");
    }
    if (err != ESP_OK) {
        reply.status = 0;
        return reply;
    }
    reply.result = aka_scrobble_classify(service, reply.status, buffers->answer, &reply.ignored);
    return reply;
}

void aka_scrobble_now_playing(const aka_scrobble_config_t *config,
                              const aka_scrobble_entry_t *entry)
{
    const unsigned services = aka_scrobble_configured(config);
    buffers_t buffers;
    if (services == 0 || !buffers_alloc(&buffers)) {
        return;
    }
    for (unsigned service = AKA_SCROBBLE_LB; service <= AKA_SCROBBLE_LASTFM; service <<= 1) {
        if (services & service) {
            const reply_t reply = send(config, service, entry, 1, true, &buffers);
            ESP_LOGI(TAG, "now playing service=%s ok=%d", aka_scrobble_service_name(service),
                     reply.result == AKA_SCROBBLE_OK ? 1 : 0);
        }
    }
    buffers_free(&buffers);
}

// ---------------- a pass ----------------

typedef struct {
    aka_scrobble_queue_t *queue;
    uint32_t base;       // the number of the first line when the pass began
    uint32_t generation; // of the file the marks are for
    uint8_t *marks;      // by number - base: the services through with it
    bool marked; // the file has something to shed
    bool found;  // the file holds an entry
    buffers_t buffers;
    aka_scrobble_entry_t *entries; // AKA_SCROBBLE_BATCH_MAX
    uint32_t *numbers;
    size_t count;
    size_t limit;
    unsigned service;
    unsigned configured;
} pass_t;

static bool take(void *ctx, uint32_t number, const aka_scrobble_entry_t *entry)
{
    pass_t *pass = ctx;
    const uint32_t at = number - pass->base;
    if (at >= MARKS) {
        return false;
    }
    pass->found = true;
    // Every service that is left has it: a token was taken away since.
    if ((entry->done & pass->configured) == pass->configured) {
        pass->marked = true;
    }
    // Without a time it cannot be sent; it gets one when the clock is set.
    if (((entry->done | pass->marks[at]) & pass->service) == 0 && entry->start > 0) {
        pass->entries[pass->count] = *entry;
        pass->numbers[pass->count] = number;
        pass->count++;
    }
    return pass->count < pass->limit;
}

static esp_err_t collect(pass_t *pass, uint32_t from)
{
    pass->count = 0;
    aka_scrobble_port_lock();
    esp_err_t err = ESP_FAIL;
    if (pass->queue->generation == pass->generation) {
        err = aka_scrobble_queue_read(pass->queue, from, take, pass);
    }
    aka_scrobble_port_unlock();
    return err;
}

static void mark(pass_t *pass)
{
    for (size_t i = 0; i < pass->count; i++) {
        pass->marks[pass->numbers[i] - pass->base] |= (uint8_t)pass->service;
    }
    pass->marked = true;
}

static void accepted(pass_t *pass, const reply_t *reply)
{
    const char *name = aka_scrobble_service_name(pass->service);
    mark(pass);
    ESP_LOGI(TAG, "submit n=%u service=%s ok=1", (unsigned)pass->count, name);
    if (reply->ignored > 0) {
        ESP_LOGW(TAG, "ignored n=%u service=%s", reply->ignored, name);
    }
}

// False: the service will not take anything now.
static bool serve(pass_t *pass, const aka_scrobble_config_t *config, aka_scrobble_state_t *state,
                  int64_t now_ms, bool *more)
{
    const char *name = aka_scrobble_service_name(pass->service);
    uint32_t from = pass->base;
    size_t single = 0; // entries left to send one at a time, after a rejection
    for (int batches = 0; batches < AKA_SCROBBLE_PASS_BATCHES;) {
        pass->limit = single > 0 ? 1 : AKA_SCROBBLE_BATCH_MAX;
        if (collect(pass, from) != ESP_OK || pass->count == 0) {
            return true;
        }
        const reply_t reply = send(config, pass->service, pass->entries, pass->count, false,
                                   &pass->buffers);
        if (reply.result == AKA_SCROBBLE_REJECTED && pass->count > 1) {
            single = pass->count; // find the one that is at fault
            continue;
        }
        if (reply.result == AKA_SCROBBLE_OK) {
            accepted(pass, &reply);
            aka_scrobble_forgive(state, pass->service);
        } else if (reply.result == AKA_SCROBBLE_REJECTED) {
            mark(pass);
            ESP_LOGW(TAG, "rejected service=%s status=%d", name, reply.status);
        } else {
            ESP_LOGW(TAG, "submit n=%u service=%s ok=0 status=%d", (unsigned)pass->count, name,
                     reply.status);
            if (reply.result == AKA_SCROBBLE_AUTH) {
                ESP_LOGE(TAG, "auth failed service=%s: check its token or key", name);
            }
            aka_scrobble_fail(state, pass->service, now_ms);
            return false;
        }
        from = pass->numbers[pass->count - 1] + 1;
        if (single > 0) {
            single--;
        } else {
            batches++;
        }
    }
    *more = collect(pass, from) == ESP_OK && pass->count > 0;
    return true;
}

static aka_scrobble_edit_t settle(void *ctx, uint32_t number, aka_scrobble_entry_t *entry)
{
    const pass_t *pass = ctx;
    const uint32_t at = number - pass->base;
    const unsigned done = entry->done | (at < MARKS ? pass->marks[at] : 0u);
    if ((done & pass->configured) == pass->configured) {
        return AKA_SCROBBLE_DROP;
    }
    if (done == entry->done) {
        return AKA_SCROBBLE_KEEP;
    }
    entry->done = (uint8_t)done;
    return AKA_SCROBBLE_CHANGE;
}

// False: the accepted entries are still in the file.
static bool compact(pass_t *pass)
{
    bool good = true;
    aka_scrobble_port_lock();
    if (pass->marked && pass->queue->generation == pass->generation) {
        good = aka_scrobble_queue_rewrite(pass->queue, settle, pass) == ESP_OK;
    }
    aka_scrobble_port_unlock();
    if (!good) {
        // The entries stay and go again; the services drop what they have already.
        ESP_LOGE(TAG, "queue not rewritten");
    }
    return good;
}

static bool pass_alloc(pass_t *pass)
{
    pass->marks = aka_scrobble_port_alloc(MARKS);
    pass->entries = aka_scrobble_port_alloc(AKA_SCROBBLE_BATCH_MAX * sizeof(*pass->entries));
    pass->numbers = aka_scrobble_port_alloc(AKA_SCROBBLE_BATCH_MAX * sizeof(*pass->numbers));
    return pass->marks != NULL && pass->entries != NULL && pass->numbers != NULL
           && buffers_alloc(&pass->buffers);
}

aka_scrobble_outcome_t aka_scrobble_flush(aka_scrobble_queue_t *queue,
                                          const aka_scrobble_config_t *config,
                                          aka_scrobble_state_t *state, unsigned services,
                                          const aka_scrobble_clock_t *clock)
{
    aka_scrobble_outcome_t outcome = {0};
    pass_t pass = {.queue = queue, .configured = aka_scrobble_configured(config)};
    services &= pass.configured;
    if (services == 0) {
        return outcome;
    }
    if (aka_scrobble_stamp_queue(queue, clock) != ESP_OK) {
        ESP_LOGW(TAG, "queue not stamped");
        fail_all(state, services, clock->now_ms);
        return (aka_scrobble_outcome_t){.failed = services};
    }
    aka_scrobble_port_lock();
    const esp_err_t loaded = aka_scrobble_queue_load(queue);
    pass.base = queue->dropped;
    pass.generation = queue->generation;
    aka_scrobble_port_unlock();
    if (loaded != ESP_OK || !pass_alloc(&pass)) {
        ESP_LOGW(TAG, "%s", loaded != ESP_OK ? "no queue file" : "low memory, later");
        fail_all(state, services, clock->now_ms);
        outcome.failed = services;
    } else {
        for (unsigned service = AKA_SCROBBLE_LB; service <= AKA_SCROBBLE_LASTFM; service <<= 1) {
            pass.service = service;
            bool more = false;
            if (services & service) {
                if (serve(&pass, config, state, clock->now_ms, &more)) {
                    // Nothing of an earlier failure is left to try again.
                    aka_scrobble_forgive(state, service);
                } else {
                    outcome.failed |= service;
                }
            }
            outcome.more |= more ? service : 0;
        }
        // Lines that are no entries would count as waiting for good.
        pass.marked = pass.marked || (!pass.found && queue->count > 0);
        if (!compact(&pass)) {
            // Not at once again: the same entries would go over and over.
            fail_all(state, services, clock->now_ms);
            outcome = (aka_scrobble_outcome_t){.failed = services};
        }
        buffers_free(&pass.buffers);
    }
    aka_scrobble_port_free(pass.marks);
    aka_scrobble_port_free(pass.entries);
    aka_scrobble_port_free(pass.numbers);
    return outcome;
}
