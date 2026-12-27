// The sound: MPD's HTTP stream through aka_stream into the player, and the
// session. Plain C, tested on the host.
#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_mpd_core_priv.h"
#include "aka_mpd_flac.h"
#include "esp_log.h"

#define TAG AKA_MPD_TAG

// Written by the player task when it closes a source.
static atomic_uint closed_generation;
static atomic_bool closed_ran_out;

static void on_closed(void *ctx, bool ran_out)
{
    atomic_store(&closed_ran_out, ran_out);
    atomic_store(&closed_generation, (unsigned)(uintptr_t)ctx);
}

static void enter(aka_mpd_audio_t audio)
{
    aka_mpd_core->audio = audio;
    aka_mpd_core->audio_since = aka_mpd_port_now_ms();
}

void aka_mpd_report(const char *reason)
{
    ESP_LOGE(TAG, "error %s", reason);
    char text[AKA_MPD_ERROR_BYTES];
    if (strcmp(reason, "no memory") == 0) {
        snprintf(text, sizeof(text), "Not enough memory: turn Bluetooth off");
    } else {
        snprintf(text, sizeof(text), "MPD: %.100s", reason);
    }
    aka_mpd_port_toast(text);
}

// "MP3", "FLAC", ...
static void format_text(char *out, size_t size)
{
    const char *hint = aka_mpd_core->info.hint != NULL ? aka_mpd_core->info.hint : "";
    size_t i = 0;
    for (; hint[i] != '\0' && i + 1 < size; i++) {
        out[i] = (char)toupper((unsigned char)hint[i]);
    }
    out[i] = '\0';
}

// Where the server is in its song, now.
static uint32_t position(void)
{
    const aka_mpd_core_t *core = aka_mpd_core;
    uint32_t at = core->status.elapsed_ms;
    if (core->known && core->status.state == AKA_MPD_PLAYING) {
        at += aka_mpd_port_now_ms() - core->refreshed;
    }
    const uint32_t end = core->status.duration_ms;
    return end > 0 && at > end ? end : at;
}

// What takes the title's place, or NULL.
static const char *note(void)
{
    const aka_mpd_core_t *core = aka_mpd_core;
    if (!core->conn.open) {
        return "Reconnecting";
    }
    if (core->audio == AKA_MPD_AUDIO_BUFFERING || core->audio == AKA_MPD_AUDIO_RETRY) {
        return "Buffering";
    }
    return NULL;
}

static const char *title(void)
{
    const aka_mpd_song_t *song = &aka_mpd_core->song;
    if (note() != NULL) {
        return note();
    }
    if (song->title[0] != '\0') {
        return song->title;
    }
    return song->file[0] != '\0' ? aka_mpd_basename(song->file) : "Queue empty";
}

// Playing only while it is heard: a silent player shows paused, so that the
// play key starts the sound.
static aka_session_state_t session_state(void)
{
    const aka_mpd_core_t *core = aka_mpd_core;
    if (core->status.state == AKA_MPD_STOPPED) {
        return AKA_SESSION_STOPPED;
    }
    const bool heard = core->status.state == AKA_MPD_PLAYING && core->listening && !core->held;
    return heard ? AKA_SESSION_PLAYING : AKA_SESSION_PAUSED;
}

void aka_mpd_publish(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    core->view = (aka_mpd_view_t){.connected = core->conn.open && core->known,
                                  .listening = core->listening,
                                  .status = core->status,
                                  .song = core->song};
    core->view.status.elapsed_ms = position();
    aka_mpd_port_view(&core->view);
    if (core->dormant || !core->announced) {
        return;
    }
    aka_session_info_t *info = &core->session;
    *info = (aka_session_info_t){.source = AKA_MPD_SOURCE,
                                 .state = session_state(),
                                 .position_ms = position(),
                                 .duration_ms = core->status.duration_ms};
    snprintf(info->title, sizeof(info->title), "%.*s", (int)sizeof(info->title) - 1, title());
    aka_mpd_copy(info->artist, sizeof(info->artist), core->song.artist);
    aka_mpd_copy(info->album, sizeof(info->album), core->song.album);
    format_text(info->format, sizeof(info->format));
    aka_mpd_port_session(info);
}

void aka_mpd_audio_drop(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    core->generation++; // what that source still says does not count
    // First the stream: a player waiting for its data is let go at once.
    aka_stream_close(core->stream);
    core->stream = NULL;
    if (core->audio == AKA_MPD_AUDIO_PLAYING) {
        aka_mpd_port_stop_player();
    }
    core->held = false;
    core->info = (aka_stream_info_t){0};
    enter(AKA_MPD_AUDIO_OFF);
}

void aka_mpd_audio_listen(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    if (!core->listening) {
        core->wanted_at = aka_mpd_port_now_ms();
        core->sounded = false;
        core->failures = 0;
    }
    core->listening = true;
}

// Ends listening: the server goes on, the player is silent.
static void give_up(const char *reason)
{
    aka_mpd_audio_drop();
    aka_mpd_core->listening = false;
    aka_mpd_report(reason);
}

bool aka_mpd_audio_gave_way(void)
{
    // While we have no sound of our own, anything the player holds is someone
    // else's.
    const bool silent = aka_mpd_core->listening
                        && aka_mpd_core->audio != AKA_MPD_AUDIO_PLAYING
                        && aka_mpd_core->audio != AKA_MPD_AUDIO_OFF;
    if (silent && aka_mpd_port_player_busy()) {
        aka_mpd_yield();
        return true;
    }
    return false;
}

static void retry_later(const char *reason)
{
    aka_mpd_core_t *core = aka_mpd_core;
    ESP_LOGW(TAG, "stream %s", reason);
    aka_mpd_audio_drop();
    if (++core->failures >= AKA_MPD_STREAM_TRIES) {
        give_up("stream failed");
        return;
    }
    enter(AKA_MPD_AUDIO_RETRY);
}

static void start_stream(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    char server[AKA_MPD_SERVER_BYTES];
    char password[AKA_MPD_PASSWORD_BYTES];
    char url[AKA_STREAM_URL_MAX];
    aka_mpd_port_settings(server, url, password);
    memset(password, 0, sizeof(password));
    if (url[0] == '\0') {
        give_up("set mpd_stream");
        return;
    }
    aka_mpd_port_stop_player(); // the output is ours from now on
    const esp_err_t err = aka_stream_open(url, &core->stream);
    if (err != ESP_OK) {
        core->stream = NULL;
        give_up(err == ESP_ERR_NO_MEM ? "no memory" : "bad stream address");
        return;
    }
    ESP_LOGI(TAG, "stream start");
    enter(AKA_MPD_AUDIO_OPENING);
}

static const char *play_reason(esp_err_t err)
{
    switch (err) {
    case ESP_ERR_NOT_SUPPORTED: return "stream format unsupported";
    case ESP_ERR_NO_MEM: return "no memory";
    default: return "playback failed";
    }
}

// Gives the player a source over what is buffered.
static void start_sound(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    aka_src_t *src = NULL;
    const unsigned generation = ++core->generation;
    if (aka_stream_source(core->stream, on_closed, (void *)(uintptr_t)generation, &src)
        != ESP_OK) {
        return; // the last one is not closed yet: at the next step
    }
    atomic_store(&closed_generation, 0);
    // A FLAC stream that runs already is joined at a frame the decoder would
    // not take.
    if (core->info.hint != NULL && strcmp(core->info.hint, "flac") == 0) {
        aka_src_t *joined = NULL;
        if (aka_mpd_flac_wrap(src, &joined) != ESP_OK) {
            src->close(src);
            give_up("no memory");
            return;
        }
        src = joined;
    }
    core->held = false;
    aka_mpd_publish();
    const esp_err_t err = aka_mpd_port_play(src, core->info.hint, &core->session);
    if (err == ESP_OK) {
        if (!core->sounded) {
            ESP_LOGI(TAG, "playing ms=%u",
                     (unsigned)(aka_mpd_port_now_ms() - core->wanted_at));
        }
        core->sounded = true;
        core->errored = false;
        core->ending = false;
        enter(AKA_MPD_AUDIO_PLAYING);
        return;
    }
    // The player has closed the source. One that ran out had too little.
    const bool short_of_data = atomic_load(&closed_generation) == generation
                               && atomic_load(&closed_ran_out);
    if (err == ESP_ERR_NO_MEM || err == ESP_ERR_NOT_SUPPORTED) {
        give_up(play_reason(err));
    } else if (short_of_data) {
        retry_later("too little data");
    } else {
        give_up(play_reason(err));
    }
}

static void stream_failed(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    const aka_stream_error_t error = core->info.error;
    if (error == AKA_STREAM_ERR_NO_MEMORY) {
        give_up("no memory");
    } else if (error == AKA_STREAM_ERR_UNSUPPORTED) {
        give_up("stream format unsupported");
    } else {
        retry_later(aka_stream_error_text(error));
    }
}

// OPENING and BUFFERING: until there is enough for the player.
static void wait_data(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    aka_stream_info(core->stream, &core->info);
    if (core->info.state == AKA_STREAM_FAILED) {
        stream_failed();
    } else if (core->info.state == AKA_STREAM_FINISHED) {
        retry_later("ended");
    } else if (core->info.state == AKA_STREAM_READY) {
        start_sound();
    } else if (aka_mpd_port_now_ms() - core->audio_since >= AKA_MPD_OPEN_TIMEOUT_MS) {
        retry_later("silent");
    }
}

static void playing(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    if (atomic_load(&closed_generation) != core->generation) {
        // Data is coming through: a later failure is a new one.
        if (aka_mpd_port_now_ms() - core->audio_since >= AKA_MPD_STREAM_RETRY_MS) {
            core->failures = 0;
        }
        aka_stream_info(core->stream, &core->info);
        return;
    }
    if (atomic_load(&closed_ran_out)) {
        enter(AKA_MPD_AUDIO_BUFFERING);
    } else if (aka_mpd_port_player_busy()) {
        aka_mpd_yield();
    } else if (core->errored) {
        give_up("playback failed");
    } else if (!core->ending) {
        // An error is told by an event, which may still be on its way.
        core->ending = true;
        core->ending_since = aka_mpd_port_now_ms();
    } else if (aka_mpd_port_now_ms() - core->ending_since >= AKA_MPD_PLAYER_NEWS_MS) {
        ESP_LOGI(TAG, "stopped: player"); // `stop` was typed, or power is low
        core->listening = false;
        aka_mpd_audio_drop();
    }
}

void aka_mpd_audio_step(void)
{
    aka_mpd_core_t *core = aka_mpd_core;
    const bool wanted = core->conn.open && core->known && core->listening
                        && core->status.state == AKA_MPD_PLAYING;
    if (!wanted) {
        if (core->audio != AKA_MPD_AUDIO_OFF) {
            aka_mpd_audio_drop();
            ESP_LOGI(TAG, "stream stop");
        }
        return;
    }
    switch (core->audio) {
    case AKA_MPD_AUDIO_OFF:
        start_stream();
        break;
    case AKA_MPD_AUDIO_RETRY:
        if (aka_mpd_port_now_ms() - core->audio_since >= AKA_MPD_STREAM_RETRY_MS) {
            start_stream();
        }
        break;
    case AKA_MPD_AUDIO_OPENING:
    case AKA_MPD_AUDIO_BUFFERING:
        wait_data();
        break;
    case AKA_MPD_AUDIO_PLAYING:
        playing();
        break;
    }
}
