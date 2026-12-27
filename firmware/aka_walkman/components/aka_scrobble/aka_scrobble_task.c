// The task that watches the player: what plays, for how long, and the entry in
// the queue the moment it counts. Also the module and the `scrobble` command.
// The task's stack is in PSRAM: it reads and writes the card, never flash.
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_events.h"
#include "aka_module.h"
#include "aka_player.h"
#include "aka_scrobble_board.h"
#include "aka_scrobble_port.h"
#include "aka_scrobble_track.h"
#include "aka_tags.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define TAG AKA_SCROBBLE_TAG
#define MODULE_PRIORITY 325 // a feature: after the player, the card and settings
#define TASK_STACK_BYTES (10 * 1024) // tags of a file
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define QUEUE_LENGTH 16
#define STEP_MS 500
#define US_PER_MS 1000

typedef enum {
    MSG_TRACK,
    MSG_PLAYING,
    MSG_NOT_PLAYING,
    MSG_CARD_IN,
    MSG_CARD_OUT,
    MSG_CLOCK,
} msg_type_t;

typedef struct {
    msg_type_t type;
    int queue_index; // MSG_TRACK
    int64_t at_ms;   // when it happened
} msg_t;

// In PSRAM.
typedef struct {
    char path[AKA_QUEUE_PATH_MAX];
    aka_queue_entry_t queued;
    aka_tags_t tags;
    aka_session_info_t session;
    aka_scrobble_entry_t meta;
    aka_scrobble_entry_t done;
    aka_scrobble_track_t track;
} work_t;

static QueueHandle_t queue;
static work_t *work;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / US_PER_MS;
}

static void copy_text(char *out, const char *text)
{
    strlcpy(out, text, AKA_SCROBBLE_TEXT_BYTES);
}

// The length of a CUE track, or of the whole file.
static uint32_t length_ms(const aka_queue_entry_t *entry, uint32_t file_ms)
{
    if (entry->end_ms > entry->start_ms) {
        return entry->end_ms - entry->start_ms;
    }
    return file_ms > entry->start_ms ? file_ms - entry->start_ms : 0;
}

// What plays now into work->meta. False: nothing that can be told.
static bool describe(int queue_index, uint32_t *duration_ms)
{
    work->meta = (aka_scrobble_entry_t){0};
    *duration_ms = 0;
    unsigned cue = 0;
    const esp_err_t err = aka_player_current_path(work->path, sizeof(work->path));
    if (err == ESP_ERR_NOT_SUPPORTED) {
        // Another component's byte source: only what it says about it.
        if (aka_session_info(&work->session) != ESP_OK) {
            return false;
        }
        copy_text(work->meta.artist, work->session.artist);
        copy_text(work->meta.title, work->session.title);
        copy_text(work->meta.album, work->session.album);
        *duration_ms = work->session.duration_ms;
        return true;
    }
    if (err != ESP_OK) {
        return false;
    }
    if (aka_tags_read(work->path, &work->tags) == ESP_OK) {
        copy_text(work->meta.artist, work->tags.artist);
        copy_text(work->meta.title, work->tags.title);
        copy_text(work->meta.album, work->tags.album);
        *duration_ms = work->tags.duration_ms;
    }
    if (queue_index >= 0 && aka_queue_get((size_t)queue_index, &work->queued) == ESP_OK
        && work->queued.cue_track > 0 && strcmp(work->queued.path, work->path) == 0) {
        cue = work->queued.cue_track;
        *duration_ms = length_ms(&work->queued, *duration_ms);
    }
    aka_scrobble_describe(&work->meta, work->path, cue);
    return true;
}

static void record(aka_scrobble_entry_t *entry)
{
    aka_scrobble_queue_t *file = aka_scrobble_store_queue();
    entry->boot = aka_scrobble_store_clock().boot;
    const int64_t before = now_ms();
    aka_scrobble_port_lock();
    const esp_err_t err = aka_scrobble_queue_append(file, entry);
    aka_scrobble_port_unlock();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "not queued rc=%s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "queued ms=%d", (int)(now_ms() - before));
    uint32_t gone = 0;
    aka_scrobble_port_lock();
    const esp_err_t trimmed = aka_scrobble_queue_trim(file, AKA_SCROBBLE_QUEUE_MAX, &gone);
    aka_scrobble_port_unlock();
    if (trimmed != ESP_OK) {
        ESP_LOGW(TAG, "queue not trimmed rc=%s", esp_err_to_name(trimmed));
    }
    aka_scrobble_net_notify(AKA_SCROBBLE_NET_TRIGGER);
}

static aka_scrobble_now_t now_at(int64_t at_ms)
{
    return (aka_scrobble_now_t){
        .now_ms = at_ms,
        .unix_now = aka_scrobble_store_unix_now(),
        .fast = aka_scrobble_store_fast(),
    };
}

static void step(bool playing, int64_t at_ms)
{
    const aka_scrobble_now_t now = now_at(at_ms);
    const bool heard = work->track.heard;
    const bool counts = aka_scrobble_track_step(&work->track, playing, &now, &work->done);
    if (!heard && work->track.heard) {
        aka_scrobble_net_playing(&work->track.entry); // "now playing"
    }
    if (counts) {
        record(&work->done);
    }
}

static void new_track(const msg_t *msg)
{
    const bool playing = work->track.playing;
    step(false, msg->at_ms); // the last track up to here
    uint32_t duration_ms = 0;
    const bool known = describe(msg->queue_index, &duration_ms);
    const aka_scrobble_now_t now = now_at(msg->at_ms);
    aka_scrobble_track_new(&work->track, known ? &work->meta : NULL, duration_ms, &now);
    step(playing, msg->at_ms);
}

// The card's queue is counted while nothing waits for it, so that a record
// later only appends.
static void look_at_card(void)
{
    if (aka_scrobble_store_count() > 0) {
        aka_scrobble_net_notify(AKA_SCROBBLE_NET_TRIGGER);
    }
}

static void handle(const msg_t *msg)
{
    switch (msg->type) {
    case MSG_TRACK:
        new_track(msg);
        break;
    case MSG_PLAYING:
        step(true, msg->at_ms);
        break;
    case MSG_NOT_PLAYING:
        step(false, msg->at_ms);
        break;
    case MSG_CARD_IN:
    case MSG_CARD_OUT:
        aka_scrobble_port_lock();
        aka_scrobble_queue_forget(aka_scrobble_store_queue());
        aka_scrobble_port_unlock();
        if (msg->type == MSG_CARD_IN) {
            look_at_card();
        }
        break;
    case MSG_CLOCK: {
        // Now, not at the next submission: the times are still exact.
        const aka_scrobble_clock_t clock = aka_scrobble_store_clock();
        if (aka_scrobble_stamp_queue(aka_scrobble_store_queue(), &clock) != ESP_OK) {
            ESP_LOGW(TAG, "queue not stamped");
        }
        aka_scrobble_net_notify(AKA_SCROBBLE_NET_TRIGGER);
        break;
    }
    }
}

static void tracker_task(void *arg)
{
    (void)arg;
    look_at_card();
    for (;;) {
        // Time is only counted while something plays that may still be recorded.
        const bool counting = work->track.playing && work->track.play.active
                              && !work->track.play.recorded;
        msg_t msg;
        if (xQueueReceive(queue, &msg, counting ? pdMS_TO_TICKS(STEP_MS) : portMAX_DELAY)
            == pdTRUE) {
            handle(&msg);
        } else {
            step(true, now_ms());
        }
    }
}

static void post(msg_type_t type, int queue_index)
{
    const msg_t msg = {.type = type, .queue_index = queue_index, .at_ms = now_ms()};
    if (xQueueSend(queue, &msg, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event dropped");
    }
}

// A token, a key or the test server: whatever failed before may work now.
static bool is_account(const char *key)
{
    return strcmp(key, "lb_token") == 0 || strncmp(key, "lastfm_", 7) == 0
           || strcmp(key, "scrobble_url") == 0;
}

// In the event loop's task: only passes it on.
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    switch (id) {
    case AKA_EVENT_PLAY_TRACK_CHANGED:
        post(MSG_TRACK, (int)((const aka_event_play_t *)data)->queue_index);
        break;
    case AKA_EVENT_PLAY_STARTED:
        post(MSG_PLAYING, -1);
        break;
    case AKA_EVENT_PLAY_PAUSED:
    case AKA_EVENT_PLAY_STOPPED:
        post(MSG_NOT_PLAYING, -1);
        break;
    case AKA_EVENT_SD_MOUNTED:
        post(MSG_CARD_IN, -1);
        break;
    case AKA_EVENT_SD_REMOVED:
        post(MSG_CARD_OUT, -1);
        break;
    case AKA_EVENT_WIFI_UP:
        aka_scrobble_net_notify(AKA_SCROBBLE_NET_TRIGGER);
        break;
    case AKA_EVENT_TIME_SYNCED:
        post(MSG_CLOCK, -1);
        break;
    case AKA_EVENT_SETTING_CHANGED:
        if (is_account(((const aka_event_setting_t *)data)->key)) {
            aka_scrobble_net_notify(AKA_SCROBBLE_NET_FORGIVE);
        }
        break;
    default:
        break;
    }
}

static esp_err_t scrobble_init(void)
{
    esp_err_t err = aka_scrobble_store_init();
    if (err != ESP_OK) {
        return err;
    }
    work = aka_scrobble_port_alloc(sizeof(*work));
    queue = xQueueCreateWithCaps(QUEUE_LENGTH, sizeof(msg_t), MALLOC_CAP_SPIRAM);
    if (work == NULL || queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    err = aka_scrobble_net_init();
    if (err != ESP_OK) {
        return err;
    }
    if (xTaskCreatePinnedToCoreWithCaps(tracker_task, TAG, TASK_STACK_BYTES, NULL,
                                        TASK_PRIORITY, NULL, TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
}

static void print_status(void)
{
    static aka_scrobble_config_t config; // commands run one at a time
    aka_scrobble_store_config(&config);
    const unsigned services = aka_scrobble_configured(&config);
    memset(&config, 0, sizeof(config));
    printf("scrobble: queued=%u lb=%d lastfm=%d\n", (unsigned)aka_scrobble_store_count(),
           (services & AKA_SCROBBLE_LB) != 0, (services & AKA_SCROBBLE_LASTFM) != 0);
}

static esp_err_t cmd_scrobble(int argc, char **argv)
{
    if (work == NULL) {
        return aka_console_fail("not running");
    }
    if (argc == 2 && strcmp(argv[1], "flush") == 0) {
        aka_scrobble_net_notify(AKA_SCROBBLE_NET_FLUSH);
        return ESP_OK;
    }
    if (argc == 1 || (argc == 2 && strcmp(argv[1], "status") == 0)) {
        print_status();
        return ESP_OK;
    }
    return aka_console_fail("usage: scrobble [status | flush]");
}

AKA_MODULE(aka_scrobble, scrobble_init, MODULE_PRIORITY);
AKA_CONSOLE_CMD(scrobble, "scrobble [status] | flush: the queue of plays to submit",
                cmd_scrobble);
