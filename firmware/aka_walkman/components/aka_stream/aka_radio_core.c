// Plain C, tested on the host.
#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_radio_core.h"
#include "esp_log.h"

#define TAG AKA_RADIO_TAG
#define OPEN_FAILURES_MAX 3 // of the player to open a source that ran out

static struct {
    aka_radio_phase_t phase;
    int station; // -1: none yet
    aka_station_t entry;
    aka_stream_t *stream;
    uint32_t since;    // of the phase
    uint32_t asked_at; // when the station was asked for
    uint32_t heard_ms; // of listening, up to the last step
    uint32_t last_ms;
    bool sounded; // this station has played
    bool held;    // the player was paused under the radio; the stream stays
    bool errored; // the player met an error
    unsigned open_failures;
    unsigned generation; // of the source that counts
    char title[AKA_STREAM_TEXT_MAX]; // the last one logged
    aka_stream_info_t info;          // of the stream, at the last look
    aka_session_info_t session;
} radio = {.station = -1};

// Written by the player task when it closes a source.
static atomic_uint closed_generation;
static atomic_bool closed_ran_out;

static void on_closed(void *ctx, bool ran_out)
{
    atomic_store(&closed_ran_out, ran_out);
    atomic_store(&closed_generation, (unsigned)(uintptr_t)ctx);
}

aka_radio_phase_t aka_radio_core_phase(void)
{
    return radio.phase;
}

int aka_radio_core_station(void)
{
    return radio.phase == AKA_RADIO_IDLE ? -1 : radio.station;
}

static void enter(aka_radio_phase_t phase)
{
    radio.phase = phase;
    radio.since = aka_radio_port_now_ms();
}

// "MP3 128k"
static void format_text(char *out, size_t size)
{
    char name[8] = "";
    const char *hint = radio.info.hint != NULL ? radio.info.hint : "";
    for (size_t i = 0; hint[i] != '\0' && i < sizeof(name) - 1; i++) {
        name[i] = (char)toupper((unsigned char)hint[i]);
    }
    if (radio.info.bitrate_kbps > 0 && name[0] != '\0') {
        snprintf(out, size, "%s %uk", name, (unsigned)radio.info.bitrate_kbps);
    } else {
        snprintf(out, size, "%s", name);
    }
}

// The session as the radio stands now. `note` takes the title's place.
static void publish(aka_session_state_t state, const char *note)
{
    aka_session_info_t *info = &radio.session;
    *info = (aka_session_info_t){
        .source = AKA_RADIO_SOURCE, .state = state, .position_ms = radio.heard_ms};
    const char *title = radio.title[0] != '\0' ? radio.title : radio.entry.name;
    snprintf(info->title, sizeof(info->title), "%s", note != NULL ? note : title);
    snprintf(info->artist, sizeof(info->artist), "%s", radio.entry.name);
    format_text(info->format, sizeof(info->format));
    aka_radio_port_session(info);
}

// Lets go of the stream and, if it is the radio's, the player.
static void drop_stream(void)
{
    radio.generation++; // what that source still says does not count
    // First the stream: a player waiting for its data is let go at once.
    aka_stream_close(radio.stream);
    radio.stream = NULL;
    if (radio.phase == AKA_RADIO_PLAYING) {
        aka_radio_port_stop_player();
    }
    radio.held = false;
    radio.info = (aka_stream_info_t){0};
}

static void idle(void)
{
    drop_stream();
    aka_radio_port_session_end();
    enter(AKA_RADIO_IDLE);
}

static void fail(const char *reason, int status)
{
    if (status > 0) {
        ESP_LOGE(TAG, "%s status=%d", reason, status);
    } else {
        ESP_LOGE(TAG, "%s", reason);
    }
    char text[64];
    if (strcmp(reason, "no memory") == 0) {
        snprintf(text, sizeof(text), "Not enough memory: turn Bluetooth off");
    } else {
        snprintf(text, sizeof(text), "Radio: %s", reason);
    }
    aka_radio_port_toast(text);
    idle();
}

// Another source has taken the player: the radio is over, and so is its use of
// Wi-Fi.
static void taken_over(void)
{
    ESP_LOGI(TAG, "stopped: other source");
    radio.phase = AKA_RADIO_OPENING; // the player is not ours to stop
    idle();
    aka_radio_port_wifi(false);
}

// Station `index` of the list. false: there is none.
static bool look_up(size_t index, aka_station_t *out)
{
    aka_station_t *list = aka_radio_port_alloc(AKA_RADIO_STATIONS_MAX * sizeof(*list));
    if (list == NULL) {
        return false;
    }
    const size_t count = aka_stations_load(aka_radio_port_list_path(), list,
                                           AKA_RADIO_STATIONS_MAX);
    const bool found = index < count;
    if (found) {
        *out = list[index];
    }
    aka_radio_port_free(list);
    return found;
}

static size_t station_count(void)
{
    aka_station_t *list = aka_radio_port_alloc(AKA_RADIO_STATIONS_MAX * sizeof(*list));
    if (list == NULL) {
        return 0;
    }
    const size_t count = aka_stations_load(aka_radio_port_list_path(), list,
                                           AKA_RADIO_STATIONS_MAX);
    aka_radio_port_free(list);
    return count;
}

static void play(size_t index)
{
    aka_station_t entry;
    if (!look_up(index, &entry)) {
        ESP_LOGE(TAG, "no station n=%u", (unsigned)index);
        aka_radio_port_toast("Radio: no such station");
        return;
    }
    drop_stream();
    radio.station = (int)index;
    radio.entry = entry;
    radio.title[0] = '\0';
    radio.sounded = false;
    radio.heard_ms = 0;
    radio.open_failures = 0;
    radio.asked_at = aka_radio_port_now_ms();
    ESP_LOGI(TAG, "play n=%u name=%s", (unsigned)index, entry.name);
    aka_radio_port_wifi(true);
    aka_radio_port_stop_player(); // the output is the radio's from now on
    enter(AKA_RADIO_NETWORK);
    publish(AKA_SESSION_PLAYING, "Connecting");
}

static void pause_station(void)
{
    drop_stream();
    enter(AKA_RADIO_PAUSED);
    publish(AKA_SESSION_PAUSED, NULL);
}

static void toggle(void)
{
    if (radio.phase == AKA_RADIO_PLAYING && radio.held) {
        radio.held = false;
        radio.last_ms = aka_radio_port_now_ms();
        aka_radio_port_resume_player();
        publish(AKA_SESSION_PLAYING, NULL);
        return;
    }
    if (radio.phase == AKA_RADIO_PAUSED || radio.phase == AKA_RADIO_IDLE) {
        if (radio.station >= 0) {
            play((size_t)radio.station);
        }
        return;
    }
    pause_station();
}

static void step_station(int by)
{
    const size_t count = station_count();
    if (radio.station < 0 || count == 0) {
        return;
    }
    const size_t at = (size_t)radio.station < count ? (size_t)radio.station : 0;
    play((at + count + (size_t)by) % count);
}

static void stop(void)
{
    if (radio.phase != AKA_RADIO_IDLE) {
        idle();
        ESP_LOGI(TAG, "stopped");
    }
}

void aka_radio_core_command(const aka_radio_cmd_t *command)
{
    switch (command->op) {
    case AKA_RADIO_PLAY: play(command->index); break;
    case AKA_RADIO_STOP: stop(); break;
    case AKA_RADIO_TOGGLE: toggle(); break;
    case AKA_RADIO_NEXT: step_station(1); break;
    case AKA_RADIO_PREV: step_station(-1); break;
    case AKA_RADIO_QUIT: aka_radio_core_end(); break;
    case AKA_RADIO_PLAYER_PAUSED:
    case AKA_RADIO_PLAYER_RESUMED:
        if (radio.phase == AKA_RADIO_PLAYING) {
            radio.held = command->op == AKA_RADIO_PLAYER_PAUSED;
            radio.last_ms = aka_radio_port_now_ms();
            publish(radio.held ? AKA_SESSION_PAUSED : AKA_SESSION_PLAYING, NULL);
        }
        break;
    case AKA_RADIO_PLAYER_FAILED: radio.errored = radio.phase == AKA_RADIO_PLAYING; break;
    }
}

void aka_radio_core_end(void)
{
    stop();
    aka_radio_port_wifi(false);
}

// The title of what is being read; a new one is logged and published.
static void follow_title(void)
{
    if (radio.info.title[0] != '\0' && strcmp(radio.info.title, radio.title) != 0) {
        snprintf(radio.title, sizeof(radio.title), "%s", radio.info.title);
        ESP_LOGI(TAG, "title=%s", radio.title);
    }
}

static const char *play_reason(esp_err_t err)
{
    switch (err) {
    case ESP_ERR_NOT_SUPPORTED: return "unsupported";
    case ESP_ERR_NO_MEM: return "no memory";
    default: return "playback failed";
    }
}

// Gives the player a source over what is buffered.
static void start_sound(void)
{
    aka_src_t *src = NULL;
    const unsigned generation = ++radio.generation;
    if (aka_stream_source(radio.stream, on_closed, (void *)(uintptr_t)generation, &src) != ESP_OK) {
        return; // the last one is not closed yet: at the next step
    }
    atomic_store(&closed_generation, 0);
    follow_title();
    publish(AKA_SESSION_PLAYING, NULL);
    const esp_err_t err = aka_radio_port_play(src, radio.info.hint, &radio.session);
    if (err == ESP_OK) {
        if (!radio.sounded) {
            ESP_LOGI(TAG, "playing ms=%u", (unsigned)(aka_radio_port_now_ms() - radio.asked_at));
        }
        radio.sounded = true;
        radio.held = false;
        radio.errored = false;
        radio.open_failures = 0;
        radio.last_ms = aka_radio_port_now_ms();
        enter(AKA_RADIO_PLAYING);
        return;
    }
    // The player has closed the source. One that ran out had too little.
    const bool short_of_data = atomic_load(&closed_generation) == generation
                               && atomic_load(&closed_ran_out);
    if (short_of_data && ++radio.open_failures < OPEN_FAILURES_MAX) {
        enter(AKA_RADIO_BUFFERING);
    } else {
        fail(play_reason(err), 0);
    }
}

static void stream_failed(void)
{
    fail(aka_stream_error_text(radio.info.error),
         radio.info.error == AKA_STREAM_ERR_HTTP ? radio.info.http_status : 0);
}

static void wait_network(void)
{
    if (!aka_radio_port_wifi_up()) {
        if (aka_radio_port_now_ms() - radio.since >= AKA_RADIO_NETWORK_TIMEOUT_MS) {
            fail("no network", 0);
        }
        return;
    }
    const esp_err_t err = aka_stream_open(radio.entry.url, &radio.stream);
    if (err != ESP_OK) {
        fail(err == ESP_ERR_NO_MEM ? "no memory" : "bad address", 0);
        return;
    }
    enter(AKA_RADIO_OPENING);
}

// OPENING and BUFFERING: until there is enough for the player.
static void wait_data(void)
{
    aka_stream_info(radio.stream, &radio.info);
    if (radio.info.state == AKA_STREAM_FAILED) {
        stream_failed();
    } else if (radio.info.state == AKA_STREAM_FINISHED) {
        ESP_LOGI(TAG, "ended");
        idle();
    } else if (radio.info.state == AKA_STREAM_READY) {
        start_sound();
    } else if (radio.phase == AKA_RADIO_OPENING
               && aka_radio_port_now_ms() - radio.since >= AKA_RADIO_OPEN_TIMEOUT_MS) {
        fail("connect failed", 0);
    } else if (radio.phase == AKA_RADIO_BUFFERING) {
        publish(AKA_SESSION_PLAYING, "Buffering");
    }
}

static void playing(void)
{
    if (atomic_load(&closed_generation) == radio.generation) {
        if (atomic_load(&closed_ran_out)) {
            enter(AKA_RADIO_BUFFERING);
        } else if (aka_radio_port_player_busy()) {
            taken_over();
        } else if (radio.errored) {
            fail("playback failed", 0);
        } else {
            ESP_LOGI(TAG, "stopped: player");
            idle();
        }
        return;
    }
    const uint32_t now = aka_radio_port_now_ms();
    radio.heard_ms += radio.held ? 0 : now - radio.last_ms;
    radio.last_ms = now;
    aka_stream_info(radio.stream, &radio.info);
    follow_title();
    publish(radio.held ? AKA_SESSION_PAUSED : AKA_SESSION_PLAYING, NULL);
}

// While the radio has no sound of its own, anything the player holds is someone
// else's: the radio gives way.
static bool gave_way(void)
{
    const bool silent = radio.phase != AKA_RADIO_IDLE && radio.phase != AKA_RADIO_PLAYING;
    if (silent && aka_radio_port_player_busy()) {
        taken_over();
        return true;
    }
    return false;
}

void aka_radio_core_step(void)
{
    if (gave_way()) {
        return;
    }
    switch (radio.phase) {
    case AKA_RADIO_NETWORK: wait_network(); break;
    case AKA_RADIO_OPENING:
    case AKA_RADIO_BUFFERING: wait_data(); break;
    case AKA_RADIO_PLAYING: playing(); break;
    default: break;
    }
}
