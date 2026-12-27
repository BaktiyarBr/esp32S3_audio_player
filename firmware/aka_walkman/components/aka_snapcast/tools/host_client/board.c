// The component's own sources, unchanged, on this computer: what they ask of the
// player is faked here. The output takes frames in real time, as aka_audio and
// its DMA would, and says when the clicks of fake_snapserver.py are heard.
//
//   SNAP_SERVER   the setting snapcast_server; unset: search by mDNS
//   SNAP_SECONDS  how long to stay in the mode (default 20)
//   SNAP_VOLUME   the player's volume at the start (default 30)
//   SNAP_PPM      how much too slow (-) or fast (+) the output's clock is
//   SNAP_SCRIPT   "5:toggle,8:toggle,10:volume 40" (seconds after the start)
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "aka_audio.h"
#include "aka_dsp.h"
#include "aka_events.h"
#include "aka_mode.h"
#include "aka_player.h"
#include "aka_session.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_wifi.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/idf_additions.h"
#include "mdns.h"

#define BLOCK 480 // frames of one DMA buffer, and of one call of the tap
#define DMA_FRAMES (8 * BLOCK)
#define RING_FRAMES (1 << 20)
#define CLICK_LEVEL 150000000 // between the tone and the click of the fake server
#define QUIET_FRAMES 12000    // a click is the first loud sample after this many
#define STALL_US 50000

ESP_EVENT_DEFINE_BASE(AKA_EVENT);

int64_t esp_timer_get_time(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
}

void board_log(char level, const char *tag, const char *format, ...)
{
    char text[256];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    printf("%.6f %c %s: %s\n", (double)esp_timer_get_time() / 1e6, level, tag, text);
}

// ---------------- the output ----------------

static struct {
    pthread_mutex_t lock;
    bool open;
    int rate;
    uint64_t written;
    uint64_t taken; // by the DMA
    uint64_t quiet;
    uint32_t underruns;
    int32_t left[RING_FRAMES];
    aka_audio_tap_fn tap;
    void *tap_ctx;
    double ppm;
} out = {.lock = PTHREAD_MUTEX_INITIALIZER};

bool aka_audio_is_open(void)
{
    return out.open;
}

esp_err_t aka_audio_open(int rate, int bits, int channels, unsigned flags)
{
    (void)channels;
    (void)flags;
    pthread_mutex_lock(&out.lock);
    out.open = true;
    out.rate = rate;
    out.written = out.taken = 0;
    out.quiet = QUIET_FRAMES;
    pthread_mutex_unlock(&out.lock);
    board_log('I', "board", "audio open rate=%d bits=%d", rate, bits);
    return ESP_OK;
}

esp_err_t aka_audio_write(const int32_t *frames, size_t n, uint32_t timeout_ms)
{
    (void)timeout_ms;
    pthread_mutex_lock(&out.lock);
    esp_err_t err = ESP_ERR_TIMEOUT;
    if (out.written + n - out.taken <= RING_FRAMES) {
        for (size_t i = 0; i < n; i++) {
            out.left[(out.written + i) % RING_FRAMES] = frames[2 * i];
        }
        out.written += n;
        err = ESP_OK;
    }
    pthread_mutex_unlock(&out.lock);
    return err;
}

esp_err_t aka_audio_flush(void)
{
    pthread_mutex_lock(&out.lock);
    out.written = out.taken;
    out.open = false; // what is dropped is not an underrun
    pthread_mutex_unlock(&out.lock);
    board_log('I', "board", "audio flush");
    return ESP_OK;
}

esp_err_t aka_audio_close(void)
{
    while (out.taken + BLOCK <= out.written) {
        usleep(5000);
    }
    pthread_mutex_lock(&out.lock);
    out.open = false;
    pthread_mutex_unlock(&out.lock);
    board_log('I', "board", "audio close");
    return ESP_OK;
}

esp_err_t aka_audio_stats(aka_audio_stats_t *stats)
{
    *stats = (aka_audio_stats_t){.underruns = out.underruns};
    return ESP_OK;
}

esp_err_t aka_audio_add_tap(aka_audio_tap_fn fn, void *ctx)
{
    out.tap_ctx = ctx;
    out.tap = fn;
    return ESP_OK;
}

esp_err_t aka_audio_remove_tap(aka_audio_tap_fn fn, void *ctx)
{
    (void)fn;
    (void)ctx;
    out.tap = NULL;
    return ESP_OK;
}

// One block every 10 ms of the output's own clock; it is heard DMA_FRAMES later.
static void *output_thread(void *arg)
{
    (void)arg;
    static int32_t block[BLOCK * 2];
    int64_t due = 0;
    bool starved = false;
    for (;;) {
        usleep(1000);
        pthread_mutex_lock(&out.lock);
        const int64_t now = esp_timer_get_time();
        const bool started = out.open && (out.taken > 0 || out.written >= (uint64_t)out.rate / 10);
        if (!started) {
            due = now;
            starved = false;
            pthread_mutex_unlock(&out.lock);
            continue;
        }
        if (now < due) {
            pthread_mutex_unlock(&out.lock);
            continue;
        }
        const int64_t block_us =
            (int64_t)(BLOCK * 1e6 / (out.rate * (1.0 + out.ppm * 1e-6)) + 0.5);
        if (out.taken + BLOCK > out.written) {
            out.underruns += !starved;
            starved = true;
            due = now + block_us;
            pthread_mutex_unlock(&out.lock);
            continue;
        }
        starved = false;
        if (now - due > STALL_US) { // this computer, not the client
            board_log('W', "board", "output thread stalled ms=%d", (int)((now - due) / 1000));
        }
        for (int i = 0; i < BLOCK; i++) {
            const int32_t value = out.left[(out.taken + i) % RING_FRAMES];
            block[2 * i] = block[2 * i + 1] = value;
            const bool loud = value > CLICK_LEVEL || value < -CLICK_LEVEL;
            if (loud && out.quiet >= QUIET_FRAMES) {
                const double heard = due + (DMA_FRAMES + i) * 1e6 / out.rate;
                board_log('I', "board", "click heard=%.6f", heard / 1e6);
            }
            out.quiet = loud ? 0 : out.quiet + 1;
        }
        out.taken += BLOCK;
        due += block_us;
        pthread_mutex_unlock(&out.lock);
        if (out.tap != NULL) {
            out.tap(out.tap_ctx, block, BLOCK);
        }
    }
    return NULL;
}

// ---------------- the rest of the player ----------------

static int volume = 30;

int aka_dsp_volume(void)
{
    return volume;
}

esp_err_t aka_dsp_set_volume(int percent)
{
    if (percent < 0 || percent > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    volume = percent;
    board_log('I', "board", "player volume=%d", volume);
    return ESP_OK;
}

esp_err_t aka_settings_get_str(const char *key, char *text, size_t size)
{
    (void)key;
    const char *server = getenv("SNAP_SERVER");
    snprintf(text, size, "%s", server != NULL ? server : "");
    return ESP_OK;
}

void aka_setting_register(aka_setting_t *setting)
{
    (void)setting;
}

esp_err_t aka_ui_toast(const char *text)
{
    board_log('I', "board", "toast \"%s\"", text);
    return ESP_OK;
}

esp_err_t aka_wifi_acquire(const char *reason)
{
    (void)reason;
    return ESP_OK;
}

esp_err_t aka_wifi_release(const char *reason)
{
    (void)reason;
    return ESP_OK;
}

bool aka_wifi_is_up(void)
{
    return true;
}

void aka_wifi_streaming(bool on)
{
    (void)on;
}

esp_err_t aka_player_stop(void)
{
    return ESP_OK;
}

static struct {
    aka_session_ops_t ops;
    char shown[200];
} screen;

esp_err_t aka_session_register(const char *source, const aka_session_ops_t *ops,
                               aka_session_t **session)
{
    (void)source;
    screen.ops = *ops;
    *session = (aka_session_t *)&screen;
    return ESP_OK;
}

esp_err_t aka_session_publish(aka_session_t *session, const aka_session_info_t *info)
{
    (void)session;
    static const char *const states[] = {"stopped", "playing", "paused"};
    char text[sizeof(screen.shown)];
    snprintf(text, sizeof(text), "title=\"%s\" format=\"%s\" %s", info->title, info->format,
             states[info->state]);
    if (strcmp(text, screen.shown) != 0) {
        strcpy(screen.shown, text);
        board_log('I', "board", "screen %s", text);
    }
    return ESP_OK;
}

esp_err_t aka_session_activate(aka_session_t *session)
{
    (void)session;
    return ESP_OK;
}

void aka_session_unregister(aka_session_t *session)
{
    (void)session;
}

// ---------------- tasks and mDNS ----------------

typedef struct {
    TaskFunction_t fn;
    void *arg;
} task_start_t;

static void *run_task(void *arg)
{
    const task_start_t *start = arg;
    start->fn(start->arg);
    return NULL;
}

BaseType_t xTaskCreatePinnedToCoreWithCaps(TaskFunction_t fn, const char *name, uint32_t stack,
                                           void *arg, int priority, TaskHandle_t *task, int core,
                                           uint32_t caps)
{
    (void)name;
    (void)stack;
    (void)priority;
    (void)core;
    (void)caps;
    static task_start_t start;
    static pthread_t thread; // there is one task
    start = (task_start_t){.fn = fn, .arg = arg};
    *task = &thread;
    return pthread_create(&thread, NULL, run_task, &start) == 0 ? pdPASS : 0;
}

void vTaskDeleteWithCaps(TaskHandle_t task)
{
    pthread_join(*(pthread_t *)task, NULL);
}

// The first IPv4 answer of `avahi-browse`.
static mdns_result_t *browse(const char *service, const char *proto)
{
    static mdns_ip_addr_t address;
    static mdns_result_t result;
    mdns_result_t *found = NULL;
    char command[128];
    snprintf(command, sizeof(command), "timeout 3 avahi-browse -rpt %s.%s 2>/dev/null", service,
             proto);
    FILE *pipe = popen(command, "r");
    if (pipe == NULL) {
        return NULL;
    }
    char line[512];
    while (found == NULL && fgets(line, sizeof(line), pipe) != NULL) {
        unsigned part[4];
        unsigned port = 0;
        if (line[0] == '='
            && sscanf(line, "=;%*[^;];IPv4;%*[^;];%*[^;];%*[^;];%*[^;];%u.%u.%u.%u;%u", &part[0],
                      &part[1], &part[2], &part[3], &port)
                   == 5) {
            address = (mdns_ip_addr_t){0};
            for (int i = 0; i < 4; i++) {
                address.addr.u_addr.ip4.part[i] = (uint8_t)part[i];
            }
            result = (mdns_result_t){.addr = &address, .port = (uint16_t)port};
            found = &result;
        }
    }
    pclose(pipe);
    return found;
}

mdns_search_once_t *mdns_query_async_new(const char *name, const char *service,
                                         const char *proto, uint16_t type, uint32_t timeout_ms,
                                         size_t max, mdns_query_notify_t notifier)
{
    (void)name;
    (void)type;
    (void)timeout_ms;
    (void)max;
    static mdns_search_once_t search;
    search.results = browse(service, proto);
    notifier(&search);
    return &search;
}

bool mdns_query_async_get_results(mdns_search_once_t *search, uint32_t timeout_ms,
                                  mdns_result_t **results, uint8_t *count)
{
    (void)timeout_ms;
    (void)count;
    *results = search->results;
    return true;
}

esp_err_t mdns_query_async_delete(mdns_search_once_t *search)
{
    (void)search;
    return ESP_OK;
}

void mdns_query_results_free(mdns_result_t *results)
{
    (void)results;
}

// ---------------- the mode ----------------

static aka_mode_stack_t *mode;

void aka_mode_register(aka_mode_stack_t *stack)
{
    mode = stack;
}

static void act(const char *command)
{
    int value = 0;
    if (strcmp(command, "toggle") == 0) {
        board_log('I', "board", "play/pause");
        screen.ops.play_pause(screen.ops.ctx);
    } else if (sscanf(command, "volume %d", &value) == 1) {
        board_log('I', "board", "knob volume=%d", value);
        screen.ops.set_volume(screen.ops.ctx, value);
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *text = getenv("SNAP_SECONDS");
    const double seconds = text != NULL ? atof(text) : 20.0;
    text = getenv("SNAP_VOLUME");
    volume = text != NULL ? atoi(text) : volume;
    text = getenv("SNAP_PPM");
    out.ppm = text != NULL ? atof(text) : 0.0;
    pthread_t output;
    pthread_create(&output, NULL, output_thread, NULL);
    board_log('I', "board", "mode set %s volume=%d", mode->name, volume);
    const esp_err_t err = mode->start();
    if (err != ESP_OK) {
        board_log('E', "board", "start failed rc=%d", (int)err);
        return 1;
    }
    char script[512];
    text = getenv("SNAP_SCRIPT");
    snprintf(script, sizeof(script), "%s", text != NULL ? text : "");
    char *rest = script;
    char *item = strtok_r(script, ",", &rest);
    const int64_t began = esp_timer_get_time();
    while ((esp_timer_get_time() - began) / 1e6 < seconds) {
        double at = 0;
        char command[64];
        while (item != NULL && sscanf(item, "%lf:%63[^\n]", &at, command) == 2
               && (esp_timer_get_time() - began) / 1e6 >= at) {
            act(command);
            item = strtok_r(NULL, ",", &rest);
        }
        usleep(20000);
    }
    board_log('I', "board", "mode set local");
    const esp_err_t stopped = mode->stop();
    board_log('I', "board", "stopped rc=%d volume=%d underruns=%u", (int)stopped, volume,
              (unsigned)out.underruns);
    return stopped == ESP_OK ? 0 : 1;
}

const char *esp_err_to_name(esp_err_t err)
{
    static char text[16];
    snprintf(text, sizeof(text), "0x%x", (unsigned)err);
    return text;
}
