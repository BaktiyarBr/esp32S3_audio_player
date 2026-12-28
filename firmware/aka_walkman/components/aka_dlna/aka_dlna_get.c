// The GET of aka_dlna_source.h on the board, through ESP-IDF's HTTP client.
//
// The client's calls have no deadline of their own: a server that sends a byte
// now and then keeps one going for ever. The player task, which the watchdog
// watches, therefore never makes them. Each GET has its own task that fills a
// buffer, and the caller only waits for that, for a bounded time.
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aka_dlna_av.h"
#include "aka_dlna_source.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#define TAG "dlna"
#define TIMEOUT_MS 3000 // of the client's own steps
#define OPEN_MS 4500    // for connect, redirects and head
#define READ_MS 3500    // for the next bytes; with OPEN_MS below the watchdog's 10 s
#define WAIT_MS 100
#define BUFFER_BYTES 2048
#define CHUNK_BYTES 1024
#define STORE_BYTES (32 * 1024)
#define REDIRECTS_MAX 5
#define TASK_STACK_BYTES (12 * 1024) // a TLS handshake
#define TASK_PRIORITY 4
#define TASKS_MAX 4 // a server that trickles can keep one busy for long
#define SPIRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

struct aka_dlna_get {
    StreamBufferHandle_t store;
    SemaphoreHandle_t head; // given when `answer` is there
    atomic_int owners;      // the caller and the task
    atomic_bool abandoned;  // the caller is gone
    atomic_bool ended;      // nothing more goes into the store
    bool failed;            // and not because the file ended
    bool usable;
    uint64_t from;
    // What `store` lives in. Not xStreamBufferCreateWithCaps: ESP-IDF 6.1's delete
    // for it frees a stream buffer twice and the player restarts.
    StaticStreamBuffer_t store_state;
    uint8_t store_bytes[STORE_BYTES];
    // The task's.
    esp_http_client_handle_t client;
    aka_dlna_answer_t answer;
    int64_t range_start;
    int64_t range_total;
    char location[AKA_DLNA_URI_MAX];
    char url[AKA_DLNA_URI_MAX];
};

static atomic_int running;

uint32_t aka_dlna_get_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void aka_dlna_get_alive(void)
{
    // Only a watched task may say so; asking first keeps the log quiet.
    if (esp_task_wdt_status(NULL) == ESP_OK) {
        (void)esp_task_wdt_reset();
    }
}

void *aka_dlna_get_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, SPIRAM);
}

void aka_dlna_get_release(void *memory)
{
    heap_caps_free(memory);
}

// The last of the two owners frees.
static void part_with(aka_dlna_get_t *get)
{
    if (atomic_fetch_sub(&get->owners, 1) != 1) {
        return;
    }
    if (get->store != NULL) {
        vStreamBufferDelete(get->store);
    }
    if (get->head != NULL) {
        vSemaphoreDeleteWithCaps(get->head);
    }
    aka_dlna_get_release(get);
}

// "bytes 100-199/1000"
static void content_range(aka_dlna_get_t *get, const char *value)
{
    if (strncasecmp(value, "bytes ", 6) != 0) {
        return;
    }
    char *end = NULL;
    const long long start = strtoll(value + 6, &end, 10);
    const char *slash = end != value + 6 ? strchr(end, '/') : NULL;
    if (slash == NULL || start < 0) {
        return;
    }
    get->range_start = start;
    const long long total = strtoll(slash + 1, &end, 10);
    get->range_total = end != slash + 1 && total > 0 ? total : -1;
}

static esp_err_t on_event(esp_http_client_event_t *event)
{
    aka_dlna_get_t *get = event->user_data;
    if (event->event_id != HTTP_EVENT_ON_HEADER) {
        return ESP_OK;
    }
    if (strcasecmp(event->header_key, "content-type") == 0) {
        snprintf(get->answer.type, sizeof(get->answer.type), "%s", event->header_value);
    } else if (strcasecmp(event->header_key, "content-range") == 0) {
        content_range(get, event->header_value);
    } else if (strcasecmp(event->header_key, "accept-ranges") == 0) {
        get->answer.ranges = strcasecmp(event->header_value, "bytes") == 0;
    } else if (strcasecmp(event->header_key, "location") == 0
               && strlen(event->header_value) < sizeof(get->location)) {
        strcpy(get->location, event->header_value);
    }
    return ESP_OK;
}

// The client would print an address that it cannot read: none such is given.
static bool plain_url(const char *url)
{
    const char *authority = strstr(url, "://");
    if (authority == NULL) {
        return false;
    }
    authority += 3;
    const size_t len = strcspn(authority, "/?#");
    return len > 0
           && strspn(authority, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                "0123456789.-_:")
                  >= len;
}

// Puts `location` in place of get->url. Not from https to plain http.
static bool follow(aka_dlna_get_t *get)
{
    const char *to = get->location;
    const bool secure = strncasecmp(get->url, "https://", 8) == 0;
    const char *authority = strstr(get->url, "://") + 3;
    const size_t origin = (size_t)(authority - get->url) + strcspn(authority, "/?#");
    size_t keep = 0; // of the old address
    if (strncasecmp(to, "http://", 7) == 0 || strncasecmp(to, "https://", 8) == 0) {
        keep = 0;
    } else if (to[0] == '/' && to[1] == '/') {
        keep = (size_t)(authority - get->url) - 2; // the scheme
    } else if (to[0] == '/') {
        keep = origin;
    } else if (to[0] != '\0') {
        keep = origin + strcspn(get->url + origin, "?#");
        while (keep > origin && get->url[keep - 1] != '/') {
            keep--;
        }
    } else {
        return false;
    }
    const bool slash = keep == origin && keep > 0 && to[0] != '/';
    if (keep + (slash ? 1 : 0) + strlen(to) >= sizeof(get->url)) {
        return false;
    }
    snprintf(get->url + keep, sizeof(get->url) - keep, "%s%s", slash ? "/" : "", to);
    return plain_url(get->url) && (!secure || strncasecmp(get->url, "https://", 8) == 0);
}

static bool is_redirect(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

// A client for get->url that has read the head. The status, or 0.
static int ask_once(aka_dlna_get_t *get, int64_t *length)
{
    const esp_http_client_config_t config = {
        .url = get->url,
        .timeout_ms = TIMEOUT_MS,
        .buffer_size = BUFFER_BYTES,
        .buffer_size_tx = BUFFER_BYTES,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "aka_walkman",
        .event_handler = on_event,
        .user_data = get,
    };
    get->client = esp_http_client_init(&config);
    char range[40];
    snprintf(range, sizeof(range), "bytes=%" PRIu64 "-", get->from);
    get->range_start = -1;
    get->range_total = -1;
    get->location[0] = '\0';
    get->answer = (aka_dlna_answer_t){.total = -1};
    if (get->client == NULL || esp_http_client_set_header(get->client, "Range", range) != ESP_OK
        || esp_http_client_open(get->client, 0) != ESP_OK) {
        return 0;
    }
    const int64_t said = esp_http_client_fetch_headers(get->client);
    if (said < 0) {
        return 0;
    }
    *length = esp_http_client_is_chunked_response(get->client) || said == 0 ? -1 : said;
    return esp_http_client_get_status_code(get->client);
}

static void drop_client(aka_dlna_get_t *get)
{
    if (get->client != NULL) {
        (void)esp_http_client_cleanup(get->client);
        get->client = NULL;
    }
}

// Along the redirects. true: the body can be read.
static bool ask(aka_dlna_get_t *get)
{
    int64_t length = -1;
    int status = 0;
    for (int hop = 0; hop <= REDIRECTS_MAX && !atomic_load(&get->abandoned); hop++) {
        status = ask_once(get, &length);
        if (!is_redirect(status) || !follow(get)) {
            break;
        }
        drop_client(get);
    }
    get->answer.status = status;
    const bool part = status == 206 && get->range_start == (int64_t)get->from;
    if (!part && !(status == 200 && get->from == 0)) {
        return false;
    }
    get->answer.total = part ? get->range_total : length;
    get->answer.ranges = part || get->answer.ranges;
    return true;
}

// The body into the store, until it ends or the caller goes.
static void pump(aka_dlna_get_t *get)
{
    char chunk[CHUNK_BYTES];
    while (!atomic_load(&get->abandoned)) {
        const int got = esp_http_client_read(get->client, chunk, sizeof(chunk));
        if (got <= 0) {
            get->failed = got < 0 || !esp_http_client_is_complete_data_received(get->client);
            return;
        }
        for (size_t sent = 0; sent < (size_t)got && !atomic_load(&get->abandoned);) {
            sent += xStreamBufferSend(get->store, chunk + sent, (size_t)got - sent,
                                      pdMS_TO_TICKS(WAIT_MS));
        }
    }
}

static void get_task(void *arg)
{
    aka_dlna_get_t *get = arg;
    get->usable = ask(get);
    xSemaphoreGive(get->head);
    if (get->usable) {
        pump(get);
    }
    atomic_store(&get->ended, true);
    drop_client(get);
    part_with(get);
    atomic_fetch_sub(&running, 1);
    vTaskDeleteWithCaps(NULL);
}

static bool start_task(aka_dlna_get_t *get)
{
    if (atomic_fetch_add(&running, 1) >= TASKS_MAX) {
        atomic_fetch_sub(&running, 1);
        ESP_LOGW(TAG, "too many connections still open");
        return false;
    }
    atomic_store(&get->owners, 2);
    if (xTaskCreatePinnedToCoreWithCaps(get_task, "dlna_get", TASK_STACK_BYTES, get,
                                        TASK_PRIORITY, NULL, 0, SPIRAM)
        != pdPASS) {
        atomic_store(&get->owners, 1);
        atomic_fetch_sub(&running, 1);
        return false;
    }
    return true;
}

aka_dlna_get_t *aka_dlna_get_open(const char *url, uint64_t from, uint32_t wait_ms,
                                  aka_dlna_answer_t *answer)
{
    *answer = (aka_dlna_answer_t){.total = -1};
    aka_dlna_get_t *get = aka_dlna_get_alloc(sizeof(*get));
    if (get == NULL || !plain_url(url) || strlen(url) >= AKA_DLNA_URI_MAX) {
        aka_dlna_get_release(get);
        return NULL;
    }
    memset(get, 0, sizeof(*get));
    strcpy(get->url, url);
    get->from = from;
    atomic_store(&get->owners, 1);
    get->store = xStreamBufferCreateStatic(sizeof(get->store_bytes), 1, get->store_bytes,
                                           &get->store_state);
    get->head = xSemaphoreCreateBinaryWithCaps(SPIRAM);
    if (get->store == NULL || get->head == NULL || !start_task(get)) {
        part_with(get);
        return NULL;
    }
    const bool told = xSemaphoreTake(get->head, pdMS_TO_TICKS(wait_ms < OPEN_MS ? wait_ms : OPEN_MS))
                      == pdTRUE;
    if (told) {
        *answer = get->answer;
    }
    if (!told || !get->usable) {
        aka_dlna_get_close(get);
        return NULL;
    }
    return get;
}

int aka_dlna_get_read(aka_dlna_get_t *get, void *buffer, size_t len, uint32_t wait_ms)
{
    const uint32_t most = wait_ms < READ_MS ? wait_ms : READ_MS;
    for (uint32_t waited = 0; waited < most + WAIT_MS; waited += WAIT_MS) {
        const bool ended = atomic_load(&get->ended); // before the store is looked at
        const size_t got = xStreamBufferReceive(get->store, buffer, len,
                                                ended ? 0 : pdMS_TO_TICKS(WAIT_MS));
        if (got > 0) {
            return (int)got;
        }
        if (ended) {
            return get->failed ? -1 : 0;
        }
    }
    return AKA_DLNA_GET_STALLED;
}

bool aka_dlna_get_skip(aka_dlna_get_t *get, size_t len)
{
    if (xStreamBufferBytesAvailable(get->store) < len) {
        return false;
    }
    char scrap[128];
    while (len > 0) {
        const size_t got = xStreamBufferReceive(get->store, scrap,
                                                len < sizeof(scrap) ? len : sizeof(scrap), 0);
        if (got == 0) {
            return false;
        }
        len -= got;
    }
    return true;
}

void aka_dlna_get_close(aka_dlna_get_t *get)
{
    if (get != NULL) {
        atomic_store(&get->abandoned, true);
        part_with(get);
    }
}
