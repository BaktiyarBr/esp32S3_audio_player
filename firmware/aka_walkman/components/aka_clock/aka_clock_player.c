// What the engine asks of the player, the radio, the modes and the DAC. Called
// from the clock task, or from whoever holds the engine's lock.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_audio.h"
#include "aka_clock_list.h"
#include "aka_clock_priv.h"
#include "aka_clock_state.h"
#include "aka_clock_tone.h"
#include "aka_cs43131.h"
#include "aka_dsp.h"
#include "aka_mode.h"
#include "aka_player.h"
#include "aka_queue.h"
#include "aka_session.h"
#include "aka_settings.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sdkconfig.h"

#if CONFIG_AKA_STREAM
#include "aka_radio.h"
#endif

#define TAG AKA_CLOCK_TAG_ALARM
#define LOCAL_SOURCE "local"
#define USB_STORAGE_MODE "usb_storage" // the card is the computer's then
#define START_VOLUME_DEFAULT 30        // -30 dB, as the headphone rules

AKA_CLOCK_PSRAM static aka_session_info_t session; // the engine lock's
AKA_CLOCK_PSRAM static char last_path[AKA_QUEUE_PATH_MAX];
static bool radio_asked;

void *aka_clock_port_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_clock_port_free(void *memory)
{
    heap_caps_free(memory);
}

int aka_clock_port_volume(void)
{
    return aka_dsp_volume();
}

bool aka_clock_port_set_volume(int volume)
{
    return aka_dsp_set_volume(volume) == ESP_OK; // a failure is logged there
}

int aka_clock_port_start_volume(void)
{
    int32_t value = 0;
    return aka_settings_get_int("start_vol", &value) == ESP_OK ? (int)value
                                                              : START_VOLUME_DEFAULT;
}

int aka_clock_port_headphones(void)
{
    bool present = false;
    return aka_cs43131_hp_present(&present) == ESP_OK ? present : AKA_CLOCK_PLUG_UNKNOWN;
}

static bool session_read(void)
{
    return aka_session_info(&session) == ESP_OK;
}

void aka_clock_port_player(aka_clock_player_t *out)
{
    *out = (aka_clock_player_t){.state = AKA_CLOCK_STOPPED};
    if (!session_read()) {
        return;
    }
    out->state = session.state == AKA_SESSION_PLAYING  ? AKA_CLOCK_PLAYING
                 : session.state == AKA_SESSION_PAUSED ? AKA_CLOCK_PAUSED
                                                       : AKA_CLOCK_STOPPED;
    out->position_ms = session.position_ms;
    out->duration_ms = session.duration_ms;
}

uint64_t aka_clock_port_frames(void)
{
    aka_audio_stats_t stats = {0};
    return aka_audio_stats(&stats) == ESP_OK ? stats.frames_out : 0;
}

bool aka_clock_port_pause(void)
{
    if (!session_read()) {
        return false;
    }
    esp_err_t err = ESP_OK;
    if (strcmp(session.source, LOCAL_SOURCE) == 0) {
        err = aka_player_pause(); // also tells the headphone rules not to resume
    } else if (session.state == AKA_SESSION_PLAYING) {
        err = aka_session_cmd(AKA_SESSION_CMD_PLAY_PAUSE, 0);
    }
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "pause rc=%s", esp_err_to_name(err));
    }
    return err == ESP_OK || err == ESP_ERR_INVALID_STATE; // the latter: not playing
}

static void request_local(void)
{
    const esp_err_t err = aka_mode_request(AKA_MODE_LOCAL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mode rc=%s", esp_err_to_name(err));
    }
}

void aka_clock_port_silence(bool leave)
{
#if CONFIG_AKA_STREAM
    const bool there = strcmp(aka_mode_current(), AKA_RADIO_MODE) == 0;
    if (radio_asked || there) {
        radio_asked = false;
        (void)aka_radio_stop();
        // A switch to radio mode that is still on its way is called off. A
        // switch away is not asked for while another station may follow: it
        // would overtake it. Another kind of source asks for its own mode.
        if (leave || !there) {
            request_local();
        }
    }
#else
    (void)leave;
#endif
    const esp_err_t err = aka_player_stop();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "stop rc=%s", esp_err_to_name(err));
    }
}

static bool is_radio(const char *source)
{
    return strncmp(source, AKA_CLOCK_RADIO_PREFIX, strlen(AKA_CLOCK_RADIO_PREFIX)) == 0;
}

// A station asks for its own mode. The rest plays in local mode, or where the
// card is shared with a computer, which is left alone.
bool aka_clock_port_ready(const char *source)
{
    const char *mode = aka_mode_current();
    if (is_radio(source) || strcmp(mode, AKA_MODE_LOCAL) == 0 ||
        strcmp(mode, USB_STORAGE_MODE) == 0) {
        return true;
    }
    request_local();
    return false;
}

// aka_pm powers an idle DAC up before a mute, and the headphone rules settle
// the level before this returns.
void aka_clock_port_dac_up(void)
{
    const esp_err_t err = aka_cs43131_mute(true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "dac rc=%s", esp_err_to_name(err));
    }
}

// ---------------- starting a source ----------------

static void close_tone(aka_src_t *src)
{
    heap_caps_free(src);
}

static esp_err_t start_tone(void)
{
    aka_clock_tone_t *tone = aka_clock_port_alloc(sizeof(*tone));
    if (tone == NULL) {
        return ESP_ERR_NO_MEM;
    }
    session = (aka_session_info_t){.title = "Alarm"};
    return aka_player_play_src(aka_clock_tone_init(tone, close_tone), "wav", &session);
}

static esp_err_t start_last(void)
{
    struct stat info;
    if (aka_settings_get_str("path", last_path, sizeof(last_path)) != ESP_OK ||
        last_path[0] == '\0' || stat(last_path, &info) != 0 || !S_ISREG(info.st_mode)) {
        return ESP_ERR_NOT_FOUND;
    }
    return aka_player_play(last_path);
}

#if CONFIG_AKA_STREAM
// The station of that name, else of that number; -1 for none.
static int find_station(const char *wanted)
{
    aka_station_t *stations = aka_clock_port_alloc(AKA_RADIO_STATIONS_MAX * sizeof(*stations));
    if (stations == NULL) {
        return -1;
    }
    const size_t count =
        aka_stations_load(AKA_RADIO_STATIONS_FILE, stations, AKA_RADIO_STATIONS_MAX);
    int found = -1;
    for (size_t i = 0; found < 0 && i < count; i++) {
        found = strcmp(stations[i].name, wanted) == 0 ? (int)i : -1;
    }
    int number = 0;
    if (found < 0 && count > 0 &&
        aka_clock_parse_number(wanted, 0, (int)count - 1, &number)) {
        found = number;
    }
    aka_clock_port_free(stations);
    return found;
}
#endif

static esp_err_t start_radio(const char *station)
{
#if CONFIG_AKA_STREAM
    const int index = find_station(station);
    if (index < 0) {
        return ESP_ERR_NOT_FOUND;
    }
    const esp_err_t err = aka_radio_play((size_t)index);
    radio_asked = err == ESP_OK;
    return err;
#else
    (void)station;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

// The queue is replaced once there is a first file to put into it.
static bool queue_file(void *ctx, const char *path)
{
    AKA_CLOCK_PSRAM static aka_queue_entry_t entry; // the engine lock's
    size_t *queued = ctx;
    if (strlen(path) >= sizeof(entry.path)) {
        return true;
    }
    entry = (aka_queue_entry_t){0};
    strcpy(entry.path, path);
    if (*queued == 0) {
        aka_queue_clear();
    }
    if (aka_queue_append(&entry) != ESP_OK) {
        return false;
    }
    *queued += 1;
    return true;
}

static esp_err_t start_path(const char *path)
{
    struct stat info;
    if (stat(path, &info) != 0) {
        return ESP_ERR_NOT_FOUND;
    }
    if (!S_ISDIR(info.st_mode) && !aka_clock_is_playlist(path)) {
        return aka_player_play(path);
    }
    size_t queued = 0;
    (void)aka_clock_list(path, queue_file, &queued);
    return queued > 0 ? aka_player_play_queue() : ESP_ERR_NOT_FOUND;
}

esp_err_t aka_clock_port_start(const char *source)
{
    if (strcmp(source, AKA_CLOCK_SOURCE_TONE) == 0) {
        return start_tone();
    }
    if (strcmp(aka_mode_current(), USB_STORAGE_MODE) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if (is_radio(source)) {
        return start_radio(source + strlen(AKA_CLOCK_RADIO_PREFIX));
    }
    return strcmp(source, AKA_CLOCK_SOURCE_LAST) == 0 ? start_last() : start_path(source);
}
