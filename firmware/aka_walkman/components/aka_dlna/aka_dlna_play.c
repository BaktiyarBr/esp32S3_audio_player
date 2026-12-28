// See aka_dlna_play.h. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_dlna_play.h"
#include "aka_dlna_source.h"
#include "aka_player.h"
#include "esp_log.h"

#define TAG "dlna"
#define WAIT_SLICE_MS 100
#define NO_ANSWER (-1)

static aka_dlna_play_t *the_play; // for the sources' callbacks

// ---------------- what the sources say ----------------

// Both run in the player task.
static void stream_closed(void *ctx, bool ran_out)
{
    the_play->ports.let_go(the_play->ports.ctx, (unsigned)(uintptr_t)ctx, ran_out);
}

static void ranged_closed(void *ctx)
{
    stream_closed(ctx, false);
}

// ---------------- what kind of address it is ----------------

static bool mime_is(const char *mime, const char *const *types, size_t count)
{
    const size_t len = strcspn(mime, "; ");
    for (size_t i = 0; i < count; i++) {
        if (len == strlen(types[i]) && strncasecmp(mime, types[i], len) == 0) {
            return true;
        }
    }
    return false;
}

// The part of the address after the last dot of its path, or "".
static void extension_of(const char *uri, char *out, size_t size)
{
    const size_t end = strcspn(uri, "?#");
    size_t at = end;
    while (at > 0 && uri[at - 1] != '.' && uri[at - 1] != '/') {
        at--;
    }
    const bool dotted = at > 0 && uri[at - 1] == '.';
    snprintf(out, size, "%.*s", dotted ? (int)(end - at) : 0, uri + at);
}

// The formats that the HTTP source of ticket 041 does not pass on, and what it
// cannot take for an address.
static bool needs_ranged(const aka_dlna_job_t *job)
{
    static const char *const TYPES[] = {"audio/wav", "audio/x-wav", "audio/wave",
                                        "audio/vnd.wave", "audio/mp4", "audio/x-m4a",
                                        "audio/m4a", "audio/l16"};
    static const char *const EXTENSIONS[] = {"wav", "m4a", "mp4", "l16", "pcm"};
    char extension[16];
    extension_of(job->uri, extension, sizeof(extension));
    for (size_t i = 0; i < sizeof(EXTENSIONS) / sizeof(EXTENSIONS[0]); i++) {
        if (strcasecmp(extension, EXTENSIONS[i]) == 0) {
            return true;
        }
    }
    return mime_is(job->mime, TYPES, sizeof(TYPES) / sizeof(TYPES[0]))
           || strlen(job->uri) >= AKA_STREAM_URL_MAX;
}

// "mp3", "flac", "wav", ...: for the log.
static const char *codec_name(const char *hint)
{
    const char *slash = strchr(hint, '/');
    const char *name = slash != NULL ? slash + 1 : hint;
    if (strncmp(name, "x-", 2) == 0) {
        name += 2;
    }
    return name[0] != '\0' ? name : "unknown";
}

// ---------------- letting go ----------------

// Silences our source, if the player has it, and closes the stream.
static void release(aka_dlna_play_t *play)
{
    const bool loaded = play->loaded;
    play->loaded = false;
    play->serial = 0; // what the old one says now is not news
    if (loaded) {
        const esp_err_t err = aka_player_stop();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "stop rc=%s", esp_err_to_name(err));
        }
    }
    aka_stream_close(play->stream);
    play->stream = NULL;
}

// ---------------- opening ----------------

static void fetch_failed(aka_dlna_play_t *play, int status, const char *why)
{
    ESP_LOGW(TAG, "fetch failed %d (%s)", status, why);
    play->ports.toast(play->ports.ctx, "Can't get the music");
}

static int no_memory(aka_dlna_play_t *play)
{
    ESP_LOGE(TAG, "no memory");
    play->ports.toast(play->ports.ctx, "Not enough memory");
    return AKA_DLNA_ERR_FAILED;
}

static int unsupported(aka_dlna_play_t *play)
{
    ESP_LOGW(TAG, "unsupported");
    play->ports.toast(play->ports.ctx, "Unsupported format");
    return AKA_DLNA_ERR_MIME;
}

typedef enum {
    OPEN_DONE,      // *src is there
    OPEN_FAILED,    // *code says why
    OPEN_OTHER_WAY, // the ranged source is to try
    OPEN_DROPPED,   // overtaken: nothing is to be said
} open_t;

// Waits for the stream of ticket 041 to be ready.
static open_t wait_ready(aka_dlna_play_t *play, int *code)
{
    const uint32_t since = play->ports.now_ms();
    esp_err_t err = ESP_ERR_TIMEOUT;
    while (err == ESP_ERR_TIMEOUT && play->ports.now_ms() - since < AKA_DLNA_OPEN_MS) {
        if (play->ports.overtaken(play->ports.ctx, play->job.play_id)) {
            return OPEN_DROPPED;
        }
        err = aka_stream_wait(play->stream, WAIT_SLICE_MS);
    }
    if (err == ESP_OK) {
        return OPEN_DONE;
    }
    if (err == ESP_ERR_NOT_SUPPORTED) {
        return OPEN_OTHER_WAY;
    }
    if (err == ESP_ERR_NO_MEM) {
        *code = no_memory(play);
        return OPEN_FAILED;
    }
    aka_stream_info_t info;
    aka_stream_info(play->stream, &info);
    const bool answered = info.error == AKA_STREAM_ERR_HTTP;
    fetch_failed(play, answered ? info.http_status : NO_ANSWER,
                 err == ESP_ERR_TIMEOUT ? "timeout" : aka_stream_error_text(info.error));
    *code = AKA_DLNA_ERR_NOT_FOUND;
    return OPEN_FAILED;
}

// A source over the stream, and the decoder to ask for.
static open_t take_source(aka_dlna_play_t *play, aka_src_t **src, int *code)
{
    aka_stream_info_t info;
    aka_stream_info(play->stream, &info);
    snprintf(play->hint, sizeof(play->hint), "%s", info.hint != NULL ? info.hint : "");
    play->serial = ++play->issued;
    if (aka_stream_source(play->stream, stream_closed, (void *)(uintptr_t)play->serial, src)
        != ESP_OK) {
        *code = no_memory(play);
        return OPEN_FAILED;
    }
    play->seekable = false;
    return OPEN_DONE;
}

static open_t open_streamed(aka_dlna_play_t *play, aka_src_t **src, int *code)
{
    const esp_err_t err = aka_stream_open(play->job.uri, &play->stream);
    if (err == ESP_ERR_INVALID_ARG) {
        return OPEN_OTHER_WAY;
    }
    if (err != ESP_OK) {
        play->stream = NULL;
        *code = no_memory(play);
        return OPEN_FAILED;
    }
    const open_t ready = wait_ready(play, code);
    return ready == OPEN_DONE ? take_source(play, src, code) : ready;
}

// The ranged source of the address, and the decoder to ask for. A raw L16 one
// comes dressed up as WAV.
static open_t open_ranged(aka_dlna_play_t *play, aka_src_t **src, int *code)
{
    aka_dlna_answer_t answer;
    play->serial = ++play->issued;
    const esp_err_t err = aka_dlna_range_open(
        play->job.uri, ranged_closed, (void *)(uintptr_t)play->serial, src, &answer);
    if (err == ESP_ERR_NO_MEM) {
        *code = no_memory(play);
        return OPEN_FAILED;
    }
    if (err != ESP_OK) {
        fetch_failed(play, answer.status > 0 ? answer.status : NO_ANSWER,
                     answer.status > 0 ? "server error" : "no answer");
        *code = AKA_DLNA_ERR_NOT_FOUND;
        return OPEN_FAILED;
    }
    play->seekable = (*src)->seekable;
    const char *type = play->job.mime[0] != '\0' ? play->job.mime : answer.type;
    uint32_t rate = 0;
    unsigned channels = 0;
    if (aka_dlna_l16_format(type, &rate, &channels)) {
        snprintf(play->hint, sizeof(play->hint), "wav");
        *src = aka_dlna_l16_wrap(*src, rate, channels);
        if (*src == NULL) {
            *code = no_memory(play);
            return OPEN_FAILED;
        }
        return OPEN_DONE;
    }
    char extension[16];
    extension_of(play->job.uri, extension, sizeof(extension));
    const bool named = strncasecmp(type, "audio/", 6) == 0;
    snprintf(play->hint, sizeof(play->hint), "%.*s",
             named ? (int)strcspn(type, "; ") : (int)strlen(extension),
             named ? type : extension);
    return OPEN_DONE;
}

// ---------------- playing ----------------

// What the display shows: the metadata, else the file's name.
static void describe(aka_dlna_play_t *play)
{
    const aka_dlna_job_t *job = &play->job;
    aka_session_info_t *info = &play->info;
    *info = (aka_session_info_t){.source = AKA_DLNA_SOURCE, .duration_ms = job->duration_ms};
    const size_t end = strcspn(job->uri, "?#");
    size_t name = end;
    while (name > 0 && job->uri[name - 1] != '/') {
        name--;
    }
    if (job->title[0] != '\0') {
        snprintf(info->title, sizeof(info->title), "%s", job->title);
    } else {
        snprintf(info->title, sizeof(info->title), "%.*s", (int)(end - name), job->uri + name);
    }
    snprintf(info->artist, sizeof(info->artist), "%s", job->artist);
    snprintf(info->album, sizeof(info->album), "%s", job->album);
}

static bool given_up(void *ctx)
{
    aka_dlna_play_t *play = ctx;
    return play->ports.overtaken(play->ports.ctx, play->job.play_id);
}

// Hands `src` to the player, which takes it over. 0, or the UPnP error.
static int hand_over(aka_dlna_play_t *play, aka_src_t *src)
{
    describe(play);
    aka_dlna_source_limit(AKA_DLNA_CALL_MS, given_up, play);
    const esp_err_t err = aka_player_play_src(src, play->hint, &play->info);
    aka_dlna_source_unlimit();
    if (err == ESP_OK) {
        play->loaded = true;
        (void)aka_session_activate(NULL); // the player's session is ours now
        return 0;
    }
    play->loaded = false;
    if (given_up(play)) {
        return AKA_DLNA_ERR_FAILED; // stopped or replaced: nothing to tell
    }
    if (err == ESP_ERR_NOT_SUPPORTED) {
        return unsupported(play);
    }
    if (err == ESP_ERR_NO_MEM) {
        return no_memory(play);
    }
    ESP_LOGE(TAG, "play rc=%s", esp_err_to_name(err));
    play->ports.toast(play->ports.ctx, err == ESP_ERR_NOT_ALLOWED ? "Audio is busy"
                                                                  : "Can't play this");
    return AKA_DLNA_ERR_FAILED;
}

static void play_address(aka_dlna_play_t *play)
{
    aka_src_t *src = NULL;
    int code = 0;
    open_t got = needs_ranged(&play->job) ? OPEN_OTHER_WAY : open_streamed(play, &src, &code);
    if (got == OPEN_OTHER_WAY) {
        aka_stream_close(play->stream);
        play->stream = NULL;
        got = open_ranged(play, &src, &code);
    }
    if (got == OPEN_DONE && play->ports.overtaken(play->ports.ctx, play->job.play_id)) {
        src->close(src); // stopped, or another one, while this was opening
        got = OPEN_DROPPED;
    }
    if (got == OPEN_DONE) {
        code = hand_over(play, src);
    }
    if (code != 0) {
        release(play);
    }
    if (got == OPEN_DROPPED) {
        release(play);
        return;
    }
    if (code == 0) {
        char url[AKA_DLNA_URI_MAX];
        aka_dlna_log_url(play->job.uri, url, sizeof(url));
        ESP_LOGI(TAG, "play url=%s codec=%s", url, codec_name(play->hint));
    }
    // The metadata's length; the player's own is read from its session later.
    play->ports.opened(play->ports.ctx, play->job.play_id, code, play->info.duration_ms);
}

// ---------------- seeking ----------------

static int seek_code(esp_err_t err)
{
    switch (err) {
    case ESP_OK: return 0;
    case ESP_ERR_NOT_SUPPORTED: return AKA_DLNA_ERR_SEEK_MODE;
    case ESP_ERR_INVALID_STATE: return AKA_DLNA_ERR_TRANSITION;
    default: return AKA_DLNA_ERR_FAILED;
    }
}

static bool paused_now(aka_dlna_play_t *play)
{
    aka_session_info_t *now = &play->now;
    return aka_session_info(now) == ESP_OK && strcmp(now->source, AKA_DLNA_SOURCE) == 0
           && now->state == AKA_SESSION_PAUSED;
}

// A source of the address that can be seeked in: by parts if the server gives
// them, else the whole file in memory. The hint stays as it was. 0, or the
// UPnP error.
static int open_seekable(aka_dlna_play_t *play, aka_src_t **src, unsigned *serial)
{
    aka_dlna_answer_t answer;
    *serial = ++play->issued;
    esp_err_t err = aka_dlna_range_open(play->job.uri, ranged_closed,
                                        (void *)(uintptr_t)*serial, src, &answer);
    if (err == ESP_OK && !(*src)->seekable) {
        (*src)->close(*src);
        *serial = ++play->issued; // the one just closed is not to count
        err = aka_dlna_copy_open(play->job.uri, AKA_DLNA_COPY_MAX, given_up, play,
                                 ranged_closed,
                                 (void *)(uintptr_t)*serial, src);
    }
    if (err == ESP_ERR_NO_MEM) {
        (void)no_memory(play);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "seek not possible: %s", esp_err_to_name(err));
        return AKA_DLNA_ERR_SEEK_MODE;
    }
    const char *type = play->job.mime[0] != '\0' ? play->job.mime : answer.type;
    uint32_t rate = 0;
    unsigned channels = 0;
    if (aka_dlna_l16_format(type, &rate, &channels)) {
        *src = aka_dlna_l16_wrap(*src, rate, channels);
        if (*src == NULL) {
            (void)no_memory(play);
            return AKA_DLNA_ERR_SEEK_MODE;
        }
    }
    return 0;
}

// Whether what the player has is still our music: another may have been started
// while something here was waiting.
static bool player_ours(aka_dlna_play_t *play)
{
    return aka_session_info(&play->now) == ESP_OK
           && strcmp(play->now.source, AKA_DLNA_SOURCE) == 0
           && play->now.state != AKA_SESSION_STOPPED;
}

// Puts a seekable source in the player's place of the one there, which plays on
// while that one is opened. 0, or the UPnP error.
static int change_to_seekable(aka_dlna_play_t *play)
{
    aka_src_t *src = NULL;
    unsigned serial = 0;
    int code = open_seekable(play, &src, &serial);
    if (code != 0) {
        return code;
    }
    if (given_up(play) || !player_ours(play)) {
        src->close(src);
        return AKA_DLNA_ERR_TRANSITION;
    }
    const bool paused = paused_now(play);
    play->serial = serial;
    code = hand_over(play, src);
    if (code != 0) {
        release(play);
        play->ports.closed(play->ports.ctx, play->job.play_id);
        return code;
    }
    play->seekable = true;
    aka_stream_close(play->stream);
    play->stream = NULL;
    if (paused) {
        (void)aka_player_pause();
    }
    return 0;
}

static void seek(aka_dlna_play_t *play, const aka_dlna_job_t *job)
{
    int code = AKA_DLNA_ERR_TRANSITION;
    if (play->loaded && job->play_id == play->job.play_id && player_ours(play)) {
        code = play->seekable ? 0 : change_to_seekable(play);
        if (code == 0) {
            aka_dlna_source_limit(AKA_DLNA_CALL_MS, given_up, play);
            code = seek_code(aka_player_seek(job->seek_ms));
            aka_dlna_source_unlimit();
        }
    }
    play->ports.sought(play->ports.ctx, job->play_id, code);
}

// ---------------- the jobs ----------------

void aka_dlna_play_init(aka_dlna_play_t *play, const aka_dlna_play_ports_t *ports)
{
    memset(play, 0, sizeof(*play));
    play->ports = *ports;
    the_play = play;
}

static void report(const char *what, esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
}

void aka_dlna_play_job(aka_dlna_play_t *play, const aka_dlna_job_t *job)
{
    const bool ours = play->loaded && job->play_id == play->job.play_id;
    switch (job->act) {
    case AKA_DLNA_DO_OPEN:
        release(play);
        play->job = *job;
        play_address(play);
        break;
    case AKA_DLNA_DO_PAUSE:
        if (ours) {
            report("pause", aka_player_pause());
        }
        break;
    case AKA_DLNA_DO_RESUME:
        if (ours) {
            report("resume", aka_player_resume());
        }
        break;
    case AKA_DLNA_DO_SEEK: seek(play, job); break;
    case AKA_DLNA_DO_STOP: release(play); break;
    case AKA_DLNA_DO_NOTHING: break;
    }
}

static bool player_free(aka_dlna_play_t *play)
{
    return aka_session_info(&play->now) == ESP_OK && play->now.state == AKA_SESSION_STOPPED;
}

// Music without an end that had to wait too long: it goes on when there is
// enough again. MP3 and AAC can start anywhere.
static bool go_on(aka_dlna_play_t *play)
{
    if (strcmp(play->hint, "mp3") != 0 && strcmp(play->hint, "aac") != 0) {
        return false;
    }
    aka_stream_info_t info;
    aka_stream_info(play->stream, &info);
    if (info.state == AKA_STREAM_FINISHED || info.state == AKA_STREAM_FAILED) {
        return false;
    }
    int code = 0;
    aka_src_t *src = NULL;
    // Something else may have been started during the wait: it is left alone.
    return wait_ready(play, &code) == OPEN_DONE && player_free(play)
           && take_source(play, &src, &code) == OPEN_DONE && hand_over(play, src) == 0;
}

void aka_dlna_play_let_go(aka_dlna_play_t *play, unsigned serial, bool ran_out)
{
    if (!play->loaded || serial != play->serial) {
        return;
    }
    play->loaded = false;
    if (ran_out && play->stream != NULL && go_on(play)) {
        return;
    }
    release(play);
    play->ports.closed(play->ports.ctx, play->job.play_id);
}

void aka_dlna_play_end(aka_dlna_play_t *play)
{
    release(play);
}
