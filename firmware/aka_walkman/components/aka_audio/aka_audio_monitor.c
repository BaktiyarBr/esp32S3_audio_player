// Underrun log and fault events, outside the feed task so that it never blocks
// on either.
#include <inttypes.h>

#include "aka_audio_port.h"
#include "aka_audio_priv.h"
#include "esp_log.h"

#define LOG_PERIOD_MS 1000
#define CLOCK_STOPPED_MS 200
#define UNDERRUN_WINDOW_MS 1000
#define UNDERRUN_LIMIT 50 // more than this in one window is a fault

static const char *TAG = "audio";

// Used by the monitor task only.
static struct {
    uint32_t logged; // underruns at the last log line
    uint32_t logged_ms;
    bool has_logged;
    uint32_t window_ms;
    uint32_t window_start; // underruns when the window began
    bool window_faulted;
} monitor;

static void post(aka_audio_fault_t reason, uint32_t underruns)
{
    const aka_event_audio_fault_t fault = {.reason = reason, .underruns = underruns};
    aka_audio_port_post_fault(&fault);
}

static void check_clock(uint32_t now_ms)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    bool stopped = audio_state.active && !audio_state.clock_fault
                   && (int32_t)(now_ms - audio_state.last_progress_ms) >= CLOCK_STOPPED_MS;
    audio_state.clock_fault = audio_state.clock_fault || stopped;
    uint32_t underruns = audio_state.underruns;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    if (stopped) {
        ESP_LOGE(TAG, "fault: no output for %d ms (DAC clock stopped)", CLOCK_STOPPED_MS);
        post(AKA_AUDIO_FAULT_CLOCK_STOPPED, underruns);
    }
}

static void check_underruns(uint32_t now_ms)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    uint32_t underruns = audio_state.underruns;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);

    if (underruns != monitor.logged
        && (!monitor.has_logged || now_ms - monitor.logged_ms >= LOG_PERIOD_MS)) {
        ESP_LOGW(TAG, "underruns=%" PRIu32, underruns);
        monitor.logged = underruns;
        monitor.logged_ms = now_ms;
        monitor.has_logged = true;
    }

    if (now_ms - monitor.window_ms >= UNDERRUN_WINDOW_MS) {
        monitor.window_ms = now_ms;
        monitor.window_start = underruns;
        monitor.window_faulted = false;
    }
    if (!monitor.window_faulted && underruns - monitor.window_start > UNDERRUN_LIMIT) {
        monitor.window_faulted = true;
        post(AKA_AUDIO_FAULT_UNDERRUNS, underruns);
    }
}

void audio_monitor_step(uint32_t now_ms)
{
    check_clock(now_ms);
    check_underruns(now_ms);
}
