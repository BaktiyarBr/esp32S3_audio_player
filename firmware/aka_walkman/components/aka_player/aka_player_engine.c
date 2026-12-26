// The player's state machine: what plays, what comes next, and the commands.
// One task calls it, so it needs no locks of its own. Plain C, tested on the
// host.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_player_priv.h"
#include "aka_player_report.h"
#include "aka_player_stream.h"
#include "esp_log.h"

#define FAILURES_MAX 5      // tracks in a row
#define PREV_RESTARTS_MS 3000
#define POSITION_LOG_MS 10000
#define DRAINED_MS 100      // what is left of a track when the output closes
#define SLEEP_BUSY_MS 1     // lets the idle task of the core run
#define SLEEP_FULL_MS 10
#define SLEEP_DRAIN_MS 20
#define STREAM_PATH "stream"

static struct {
    aka_session_state_t state;
    aka_session_state_t told; // the state of the last STARTED/PAUSED/STOPPED event
    aka_player_track_t track;
    bool output_open;
    aka_queue_entry_t entry;
    bool from_queue;
    bool from_source;     // a byte source of another component
    bool damaged;         // the track ends early, and counts as a failure
    bool counted;         // and has been counted: once, however often it is read
    bool halted;          // powering off: the card may be gone, read no more
    unsigned failures;    // in a row
    uint32_t underruns;   // the engine's count when playing started
    uint32_t last_ms;     // of the last step,
    bool was_playing;     // and whether it was playing
    uint32_t played_ms;   // towards the next position line
    aka_session_info_t session;
} player;

esp_err_t aka_player_engine_init(void)
{
    return aka_player_stream_init();
}

static void label(char *out, size_t size)
{
    aka_queue_label(&player.entry, out, size);
}

static int queue_index(void)
{
    return player.from_queue ? aka_queue_current() : -1;
}

static void publish(void)
{
    player.session.state = player.state;
    player.session.position_ms =
        player.track.codec != NULL ? aka_player_stream_position_ms() : 0;
    aka_player_session_publish_local(&player.session);
}

// Publishes the state and posts the event for it, if it is new.
static void tell(const char *note)
{
    publish();
    if (player.told == player.state) {
        return;
    }
    player.told = player.state;
    const aka_event_id_t id = player.state == AKA_SESSION_PLAYING ? AKA_EVENT_PLAY_STARTED
                              : player.state == AKA_SESSION_PAUSED ? AKA_EVENT_PLAY_PAUSED
                                                                   : AKA_EVENT_PLAY_STOPPED;
    aka_player_report_event(id, queue_index(), ESP_OK, note);
}

static void close_output(void)
{
    if (!player.output_open) {
        return;
    }
    const esp_err_t err = aka_audio_close(); // plays what is left
    if (err != ESP_OK) {
        ESP_LOGW(AKA_PLAYER_TAG, "output close rc=%s", esp_err_to_name(err));
    }
    player.output_open = false;
}

// Cuts off with a fade what is loaded.
static void unload(void)
{
    if (player.output_open) {
        const esp_err_t err = aka_audio_flush();
        if (err != ESP_OK) {
            ESP_LOGW(AKA_PLAYER_TAG, "flush rc=%s", esp_err_to_name(err));
        }
        close_output();
    }
    aka_player_track_close(&player.track);
}

static void stop_playback(void)
{
    unload();
    if (player.state != AKA_SESSION_STOPPED) {
        player.state = AKA_SESSION_STOPPED;
        tell("");
    }
}

static void queue_end(void)
{
    ESP_LOGI(AKA_PLAYER_TAG, "queue end");
    stop_playback();
}

static void give_up(void)
{
    ESP_LOGE(AKA_PLAYER_TAG, "giving up");
    stop_playback();
}

static void report_failure(esp_err_t err)
{
    char name[AKA_QUEUE_PATH_MAX + 8];
    label(name, sizeof(name));
    ESP_LOGE(AKA_PLAYER_TAG, "error file=%s", name);
    aka_player_report_event(AKA_EVENT_PLAY_ERROR, queue_index(), err, "");
    player.failures += player.counted ? 0 : 1;
    player.counted = true;
}

static void output_failed(void)
{
    report_failure(ESP_FAIL);
    stop_playback();
}

// The track is open: opens the output and fills it until it starts. `*damage`
// is set if the track turns out to be damaged right at the start.
static esp_err_t begin(esp_err_t *damage)
{
    const esp_err_t opened = aka_player_output_open(&player.track.info);
    if (opened != ESP_OK) {
        return opened;
    }
    player.output_open = true;
    if (player.state == AKA_SESSION_PAUSED) {
        const esp_err_t err = aka_audio_pause(true); // open() ended the pause
        if (err != ESP_OK) {
            return err;
        }
    }
    player.played_ms = 0;
    aka_player_stream_begin(&player.track, 0);
    return aka_player_stream_prefill(damage) == AKA_PLAYER_PUMP_STUCK ? ESP_FAIL : ESP_OK;
}

// The loaded track has started: says so.
static void announce(const aka_session_info_t *given, const char *hint)
{
    char name[AKA_QUEUE_PATH_MAX + 8];
    label(name, sizeof(name));
    if (player.state == AKA_SESSION_STOPPED) {
        aka_audio_stats_t stats = {0};
        aka_audio_stats(&stats);
        player.underruns = stats.underruns;
        player.state = AKA_SESSION_PLAYING;
    }
    ESP_LOGI(AKA_PLAYER_TAG, "start file=%s rate=%" PRIu32 " bits=%d", name,
             player.track.info.sample_rate, aka_player_output_bits(&player.track.info));
    aka_player_report_describe(&player.session, &player.entry, given, hint,
                               &player.track.info);
    player.session.duration_ms = aka_player_track_duration_ms(&player.track);
    publish();
    aka_player_report_event(AKA_EVENT_PLAY_TRACK_CHANGED, queue_index(), ESP_OK, "");
    tell("");
}

// Starts the track that was just opened for player.entry, or reports why it
// could not be opened. A track damaged right at the start still counts as
// started: what there is of it plays.
static esp_err_t start_loaded(esp_err_t opened, const aka_session_info_t *given,
                              const char *hint)
{
    player.damaged = false;
    player.counted = false;
    esp_err_t damage = ESP_OK;
    const esp_err_t err = opened == ESP_OK ? begin(&damage) : opened;
    if (err != ESP_OK) {
        report_failure(err);
        unload();
        return err;
    }
    announce(given, hint);
    if (damage != ESP_OK) {
        player.damaged = true;
        report_failure(damage);
    }
    return ESP_OK;
}

static esp_err_t load_file(const aka_queue_entry_t *entry, bool from_queue)
{
    const aka_queue_entry_t copy = *entry; // may be player.entry itself
    unload();
    player.entry = copy;
    player.from_queue = from_queue;
    player.from_source = false;
    return start_loaded(aka_player_track_open(&player.track, &player.entry), NULL, NULL);
}

// Plays `entry`, which the queue has just made current. What fails is skipped,
// until one plays, the queue ends or there were too many in a row.
static esp_err_t play_from_queue(aka_queue_entry_t *entry)
{
    for (;;) {
        const esp_err_t err = load_file(entry, true);
        if (err == ESP_OK) {
            return ESP_OK;
        }
        if (player.failures >= FAILURES_MAX) {
            give_up();
            return err;
        }
        if (!aka_player_queue_next(false, entry)) {
            queue_end();
            return err;
        }
    }
}

// The track has been heard to its end.
static void end_track(void)
{
    const bool damaged = player.damaged;
    close_output();
    if (!damaged) {
        char name[AKA_QUEUE_PATH_MAX + 8];
        label(name, sizeof(name));
        ESP_LOGI(AKA_PLAYER_TAG, "end file=%s", name);
        player.failures = 0;
    } else if (player.failures >= FAILURES_MAX) {
        give_up();
        return;
    }
    if (player.from_queue) {
        aka_queue_entry_t next;
        if (aka_player_queue_next(!damaged, &next)) {
            play_from_queue(&next);
        } else {
            queue_end();
        }
    } else if (damaged || player.from_source || aka_queue_repeat() == AKA_REPEAT_OFF
               || load_file(&player.entry, false) != ESP_OK) {
        stop_playback();
    }
}

// ---------------- commands ----------------

// A command that asks for sound ends a pause.
static void unpause(void)
{
    if (player.state == AKA_SESSION_PAUSED) {
        player.state = AKA_SESSION_PLAYING;
    }
}

static esp_err_t play_file(const char *path)
{
    aka_queue_entry_t entry = {0};
    if (path == NULL || strlen(path) >= sizeof(entry.path)) {
        return ESP_ERR_INVALID_ARG;
    }
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    unpause();
    aka_player_queue_leave();
    const esp_err_t err = load_file(&entry, false);
    if (err != ESP_OK) {
        stop_playback();
    }
    return err;
}

static esp_err_t play_source(const aka_player_cmd_t *command)
{
    unpause();
    unload();
    aka_player_queue_leave();
    player.entry = (aka_queue_entry_t){0};
    const bool named = command->info != NULL && command->info->source[0] != '\0';
    snprintf(player.entry.path, sizeof(player.entry.path), "%s",
             named ? command->info->source : STREAM_PATH);
    player.from_queue = false;
    player.from_source = true;
    static const aka_session_info_t nothing;
    const esp_err_t err = start_loaded(
        aka_player_track_open_src(&player.track, command->src, command->hint),
        command->info != NULL ? command->info : &nothing, command->hint);
    if (err != ESP_OK) {
        stop_playback();
    }
    return err;
}

static esp_err_t play_queue(void)
{
    aka_queue_entry_t entry;
    if (!aka_player_queue_first(&entry)) {
        return ESP_ERR_NOT_FOUND;
    }
    unpause();
    return play_from_queue(&entry);
}

static esp_err_t set_paused(bool pause)
{
    if (player.state == AKA_SESSION_STOPPED) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = aka_audio_pause(pause);
    if (err != ESP_OK) {
        return err;
    }
    player.state = pause ? AKA_SESSION_PAUSED : AKA_SESSION_PLAYING;
    tell("");
    return ESP_OK;
}

static esp_err_t next_track(void)
{
    ESP_LOGI(AKA_PLAYER_TAG, "next");
    if (aka_queue_length() == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    aka_queue_entry_t entry;
    if (!aka_player_queue_next(false, &entry)) {
        queue_end();
        return ESP_OK;
    }
    return play_from_queue(&entry);
}

// Holds the output, or lets it go on. A paused player stays paused.
static void hold(bool on)
{
    if (player.state == AKA_SESSION_PLAYING) {
        const esp_err_t err = aka_audio_pause(on);
        if (err != ESP_OK) {
            ESP_LOGW(AKA_PLAYER_TAG, "pause rc=%s", esp_err_to_name(err));
        }
    }
}

static esp_err_t seek_to(uint32_t ms)
{
    const uint32_t duration = aka_player_track_duration_ms(&player.track);
    const bool past_end = duration > 0 && ms >= duration;
    // The decoder moves first: what is buffered is dropped only if it did. The
    // output waits, so that a slow seek cannot run the buffer empty.
    hold(true);
    const esp_err_t sought = past_end ? ESP_OK : aka_player_track_seek(&player.track, ms);
    if (sought == ESP_ERR_NOT_SUPPORTED) {
        hold(false);
        return sought; // this file cannot: it plays on
    }
    const esp_err_t flushed = aka_audio_flush();
    hold(false);
    if (flushed != ESP_OK) {
        return flushed;
    }
    if (past_end) {
        end_track();
        return ESP_OK;
    }
    if (sought != ESP_OK) {
        player.damaged = true;
        report_failure(sought);
        end_track();
        return sought;
    }
    player.damaged = false;
    aka_player_stream_begin(&player.track, ms);
    esp_err_t damage = ESP_OK;
    if (aka_player_stream_prefill(&damage) == AKA_PLAYER_PUMP_STUCK) {
        output_failed();
        return ESP_FAIL;
    }
    if (damage != ESP_OK) {
        player.damaged = true;
        report_failure(damage);
    }
    publish();
    return ESP_OK;
}

// From the start again. A file that cannot seek is opened anew; a byte source
// of another component cannot be.
static esp_err_t restart(void)
{
    esp_err_t err = player.track.seekable ? seek_to(0) : ESP_ERR_NOT_SUPPORTED;
    if (err != ESP_ERR_NOT_SUPPORTED || player.from_source) {
        return err;
    }
    if (player.from_queue) {
        aka_queue_entry_t entry = player.entry;
        return play_from_queue(&entry); // if it will not open, on to the next
    }
    err = load_file(&player.entry, false);
    if (err != ESP_OK) {
        stop_playback();
    }
    return err;
}

static esp_err_t seek(uint32_t ms)
{
    if (player.state == AKA_SESSION_STOPPED) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!player.track.seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    ESP_LOGI(AKA_PLAYER_TAG, "seek ms=%" PRIu32, ms);
    return seek_to(ms);
}

static esp_err_t previous_track(void)
{
    ESP_LOGI(AKA_PLAYER_TAG, "prev");
    const bool loaded = player.state != AKA_SESSION_STOPPED;
    if (loaded
        && (!player.from_queue || aka_player_stream_position_ms() > PREV_RESTARTS_MS)) {
        return restart();
    }
    aka_queue_entry_t entry;
    if (aka_player_queue_prev(&entry)) {
        return play_from_queue(&entry);
    }
    return loaded ? restart() : ESP_ERR_NOT_FOUND;
}

// For power-off: fades out and keeps the place.
static esp_err_t shut_down(void)
{
    player.halted = true;
    if (player.state != AKA_SESSION_PLAYING) {
        return ESP_OK;
    }
    const esp_err_t err = aka_audio_pause(true);
    if (err == ESP_OK) {
        player.state = AKA_SESSION_PAUSED;
        tell(" (shutdown)");
    }
    return err;
}

esp_err_t aka_player_engine_handle(const aka_player_cmd_t *command)
{
    const bool asked_for_a_track = command->op == AKA_PLAYER_OP_PLAY
                                   || command->op == AKA_PLAYER_OP_PLAY_QUEUE
                                   || command->op == AKA_PLAYER_OP_PLAY_SRC
                                   || command->op == AKA_PLAYER_OP_NEXT
                                   || command->op == AKA_PLAYER_OP_PREV
                                   || (command->op == AKA_PLAYER_OP_TOGGLE
                                       && player.state == AKA_SESSION_STOPPED);
    if (asked_for_a_track) {
        player.failures = 0;
    }
    player.halted = false; // after a dry run the player goes on
    switch (command->op) {
    case AKA_PLAYER_OP_PLAY: return play_file(command->path);
    case AKA_PLAYER_OP_PLAY_QUEUE: return play_queue();
    case AKA_PLAYER_OP_PLAY_SRC: return play_source(command);
    case AKA_PLAYER_OP_PAUSE: return set_paused(true);
    case AKA_PLAYER_OP_RESUME: return set_paused(false);
    case AKA_PLAYER_OP_TOGGLE:
        return player.state == AKA_SESSION_STOPPED
                   ? play_queue()
                   : set_paused(player.state == AKA_SESSION_PLAYING);
    case AKA_PLAYER_OP_STOP: stop_playback(); return ESP_OK;
    case AKA_PLAYER_OP_NEXT: return next_track();
    case AKA_PLAYER_OP_PREV: return previous_track();
    case AKA_PLAYER_OP_SEEK: return seek(command->ms);
    case AKA_PLAYER_OP_TRANSFORM:
        return aka_player_stream_set_transform(command->transform, command->transform_ctx);
    case AKA_PLAYER_OP_SHUTDOWN: return shut_down();
    default: return ESP_ERR_INVALID_ARG;
    }
}

// ---------------- the work between commands ----------------

static void log_position(uint32_t now_ms)
{
    const bool playing = player.state == AKA_SESSION_PLAYING;
    if (playing && player.was_playing) {
        player.played_ms += now_ms - player.last_ms;
        if (player.played_ms >= POSITION_LOG_MS) {
            player.played_ms %= POSITION_LOG_MS;
            aka_audio_stats_t stats = {0};
            aka_audio_stats(&stats);
            ESP_LOGI(AKA_PLAYER_TAG, "pos_ms=%" PRIu32 " underruns=%" PRIu32,
                     aka_player_stream_position_ms(), stats.underruns - player.underruns);
        }
    }
    player.last_ms = now_ms;
    player.was_playing = playing;
}

// Everything is in the ring buffer: waits for it to be heard.
static uint32_t drain(void)
{
    if (player.state != AKA_SESSION_PLAYING) {
        return AKA_PLAYER_IDLE;
    }
    aka_audio_stats_t stats = {0};
    if (aka_audio_stats(&stats) == ESP_OK && stats.buffered_ms > DRAINED_MS) {
        return SLEEP_DRAIN_MS;
    }
    end_track();
    return SLEEP_BUSY_MS;
}

uint32_t aka_player_engine_step(uint32_t now_ms)
{
    log_position(now_ms);
    if (player.state == AKA_SESSION_STOPPED || player.halted) {
        return AKA_PLAYER_IDLE;
    }
    esp_err_t damage = ESP_OK;
    const aka_player_pump_t pumped = aka_player_stream_pump(&damage);
    if (damage != ESP_OK) {
        player.damaged = true;
        report_failure(damage);
    }
    publish();
    switch (pumped) {
    case AKA_PLAYER_PUMP_MORE: return SLEEP_BUSY_MS;
    case AKA_PLAYER_PUMP_FULL:
        return player.state == AKA_SESSION_PLAYING ? SLEEP_FULL_MS : AKA_PLAYER_IDLE;
    case AKA_PLAYER_PUMP_DONE: return drain();
    default: output_failed(); return AKA_PLAYER_IDLE;
    }
}
