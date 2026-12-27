#include "fake_port.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CAPTURE_FRAMES (1 << 21) // later frames are counted, not kept
#define CALLS_SIZE 4096

static bool locked[AKA_AUDIO_LOCK_COUNT];
static uint32_t now_ms;
static int32_t capture[CAPTURE_FRAMES * AKA_AUDIO_CHANNELS];
static size_t frames_taken;
static char calls[CALLS_SIZE];
static bool clock_running = true;
static esp_err_t format_result = ESP_OK;
static esp_err_t restart_result = ESP_OK;
static esp_err_t dop_result = ESP_OK;
static bool dac_dop;
static size_t frames_at_unmute;
static uint32_t underflows;
static bool pm_locked;
static int fault_count;
static aka_event_audio_fault_t last_fault;
static int preempt_steps;
static bool monitoring;
static void (*wait_hook)(void);

static void record(const char *text)
{
    size_t used = strlen(calls);
    snprintf(calls + used, sizeof(calls) - used, "%s%s", used ? " " : "", text);
}

void fake_reset(void)
{
    clock_running = true;
    format_result = ESP_OK;
    restart_result = ESP_OK;
    dop_result = ESP_OK;
    dac_dop = false;
    frames_at_unmute = 0;
    preempt_steps = 0;
    monitoring = false;
    wait_hook = NULL;
    (void)audio_engine_init(FAKE_RING_BYTES);
    (void)aka_audio_close();
    (void)aka_audio_set_sink(NULL);
    (void)aka_audio_set_process(NULL, NULL);
    frames_taken = 0;
    calls[0] = '\0';
    underflows = 0;
    fault_count = 0;
}

void fake_step(int steps)
{
    for (int i = 0; i < steps && audio_feed_step(); i++) {
        now_ms++;
    }
}

void fake_play_out(void)
{
    while (audio_buffered_frames() > 0 && audio_feed_step()) {
        now_ms++;
    }
}

size_t fake_frames(void)
{
    return frames_taken;
}

const int32_t *fake_capture(void)
{
    return capture;
}

const char *fake_calls(void)
{
    return calls;
}

void fake_forget_calls(void)
{
    calls[0] = '\0';
}

void fake_set_clock(bool running)
{
    clock_running = running;
}

void fake_fail_format(esp_err_t err)
{
    format_result = err;
}

void fake_fail_restart(esp_err_t err)
{
    restart_result = err;
}

void fake_fail_dop(esp_err_t err)
{
    dop_result = err;
}

bool fake_dac_dop(void)
{
    return dac_dop;
}

size_t fake_frames_at_unmute(void)
{
    return frames_at_unmute;
}

void fake_set_underflows(uint32_t count)
{
    underflows = count;
}

bool fake_pm_locked(void)
{
    return pm_locked;
}

int fake_fault_count(void)
{
    return fault_count;
}

aka_event_audio_fault_t fake_last_fault(void)
{
    return last_fault;
}

void fake_advance_ms(uint32_t ms)
{
    now_ms += ms;
}

void fake_set_preempting(int steps)
{
    preempt_steps = steps;
}

void fake_set_monitoring(bool on)
{
    monitoring = on;
}

void fake_on_wait(void (*fn)(void))
{
    wait_hook = fn;
}

// ---------------- the port ----------------

void aka_audio_port_lock(aka_audio_lock_t lock)
{
    assert(!locked[lock]); // a FreeRTOS mutex would deadlock here
    locked[lock] = true;
}

void aka_audio_port_unlock(aka_audio_lock_t lock)
{
    assert(locked[lock]);
    locked[lock] = false;
}

esp_err_t aka_audio_port_start_tasks(void)
{
    return ESP_OK;
}

void aka_audio_port_wake_feed(void)
{
    fake_step(preempt_steps);
}

void aka_audio_port_signal_idle(void)
{
}

void aka_audio_port_signal_space(void)
{
}

static void wait_a_step(uint32_t timeout_ms)
{
    now_ms += audio_feed_step() ? 1 : timeout_ms;
}

void aka_audio_port_wait_idle(uint32_t timeout_ms)
{
    if (wait_hook != NULL) {
        void (*fn)(void) = wait_hook;
        wait_hook = NULL;
        fn();
    }
    wait_a_step(timeout_ms);
    if (monitoring) {
        audio_monitor_step(now_ms);
    }
}

void aka_audio_port_wait_space(uint32_t timeout_ms)
{
    wait_a_step(timeout_ms);
}

uint32_t aka_audio_port_now_ms(void)
{
    return now_ms;
}

void aka_audio_port_delay_ms(uint32_t ms)
{
    char text[24];
    snprintf(text, sizeof(text), "delay=%u", (unsigned)ms);
    record(text);
    now_ms += ms;
}

void *aka_audio_port_alloc_ring(size_t bytes)
{
    return malloc(bytes);
}

esp_err_t aka_audio_port_spawn(void (*fn)(void *arg), void *arg)
{
    fn(arg);
    return ESP_OK;
}

void aka_audio_port_pm_lock(bool on)
{
    pm_locked = on;
}

void aka_audio_port_post_fault(const aka_event_audio_fault_t *fault)
{
    last_fault = *fault;
    fault_count++;
}

esp_err_t aka_audio_port_dac_format(int rate, int bits)
{
    char text[32];
    snprintf(text, sizeof(text), "format=%d/%d", rate, bits);
    record(text);
    return format_result;
}

esp_err_t aka_audio_port_dac_mute(bool mute)
{
    record(mute ? "mute=1" : "mute=0");
    frames_at_unmute = mute ? frames_at_unmute : frames_taken;
    return ESP_OK;
}

esp_err_t aka_audio_port_dac_restart(void)
{
    record("dac_restart");
    dac_dop = false;
    return restart_result;
}

// Only a change is recorded: in PCM, the usual case, the call does nothing.
esp_err_t aka_audio_port_dac_dop(bool dop)
{
    if (dop == dac_dop) {
        return ESP_OK;
    }
    record(dop ? "dop=1" : "dop=0");
    if (dop_result == ESP_OK) {
        dac_dop = dop;
    }
    return dop_result;
}

esp_err_t aka_audio_port_i2s_open(int rate, int bits)
{
    (void)rate;
    (void)bits;
    record("i2s_open");
    return ESP_OK;
}

esp_err_t aka_audio_port_i2s_write(const int32_t *frames, size_t n, size_t *written,
                                   uint32_t timeout_ms)
{
    if (!clock_running) {
        *written = 0;
        now_ms += timeout_ms;
        return ESP_ERR_TIMEOUT;
    }
    for (size_t i = 0; i < n; i++, frames_taken++) {
        if (frames_taken < CAPTURE_FRAMES) {
            memcpy(&capture[frames_taken * AKA_AUDIO_CHANNELS], &frames[i * AKA_AUDIO_CHANNELS],
                   AUDIO_FRAME_BYTES);
        }
    }
    *written = n;
    return ESP_OK;
}

void aka_audio_port_i2s_close(void)
{
    record("i2s_close");
}

uint32_t aka_audio_port_i2s_underflows(void)
{
    return underflows;
}
