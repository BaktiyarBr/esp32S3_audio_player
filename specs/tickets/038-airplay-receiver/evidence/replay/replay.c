/* Replays what a sender sent (fake.py's CSV) into upstream's own playout engine:
 * timeline, scheduler and clock map, set up as audio_receiver.c sets them up.
 * The receiver's glue around them (arm the anchor once the NTP client has three
 * answers, render 352 frames as the output drains) is repeated here.
 * usage: replay CSV LOCK_SECONDS_AFTER_SETUP */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_engine_v2.h"

#define RATE 44100
#define SPF 352
#define OUTPUT_LATENCY_NS 178000000LL /* aka_ap_output.c LATENCY_US */

static int64_t s_now_us;
int64_t esp_timer_get_time(void) { return s_now_us; }

typedef struct { char kind[8]; double t, b, c, d; char method[24]; } row_t;

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "r");
    double lock_after = atof(argv[2]);
    static row_t rows[40000];
    size_t n = 0;
    char line[160];
    double setup = 0;
    while (f && fgets(line, sizeof(line), f) && n < 40000) {
        row_t *r = &rows[n];
        if (sscanf(line, "%7[^,],%lf", r->kind, &r->t) != 2) continue;
        char *p = strchr(strchr(line, ',') + 1, ',') + 1;
        if (strcmp(r->kind, "rtsp") == 0) {
            sscanf(p, "%23[^,]", r->method);
            if (strcmp(r->method, "SETUP") == 0) setup = r->t;
        } else {
            sscanf(p, "%lf,%lf,%lf", &r->b, &r->c, &r->d);
        }
        n++;
    }

    static audio_engine_v2_t engine;
    audio_format_t format = {0};
    format.sample_rate = RATE;
    format.channels = 2;
    s_now_us = 1000000;
    if (audio_engine_v2_init(&engine, &format, AUDIO_TIMELINE_FRAME_SAMPLES,
                             AUDIO_V2_TIMELINE_BLOCKS) != ESP_OK ||
        !audio_engine_v2_set_frame_samples(&engine, AUDIO_TIMELINE_RT_FRAME_SAMPLES)) {
        return 2;
    }

    const double base = setup - 1.0; /* local clock zero */
    const double lock_at = setup + lock_after;
    static int16_t pcm[SPF * 2], out[SPF * 2];
    for (size_t i = 0; i < SPF * 2; i++) pcm[i] = 1000;

    bool pending = false, playing = false;
    uint32_t anchor_rtp = 0;
    uint64_t anchor_ns = 0;
    double next_render = 0, first_audio = 0, next_report = 5.0, first_sound = -1;
    long accepted = 0, rejected = 0, sounding = 0, silent = 0;
    size_t i = 0;
    double end = rows[n - 1].t;
    for (double t = rows[0].t; t <= end; t += 0.001) {
        s_now_us = (int64_t)((t - base) * 1e6) + 1000000;
        /* network time = local time + offset */
        const int64_t offset_ns = (int64_t)(base * 1e9) - 1000000000LL;
        for (; i < n && rows[i].t <= t; i++) {
            row_t *r = &rows[i];
            if (strcmp(r->kind, "sync") == 0) {
                anchor_rtp = (uint32_t)r->b;
                anchor_ns = (uint64_t)(r->c * 1e9);
                pending = true;
            } else if (strcmp(r->kind, "audio") == 0) {
                if (!playing) {
                    playing = true;
                    first_audio = next_render = r->t;
                    audio_engine_v2_set_playing(&engine, true);
                }
                if (audio_engine_v2_push_pcm(&engine, audio_epoch_get(&engine.epoch),
                                             (uint32_t)r->b, pcm, SPF, 2)) accepted++;
                else rejected++;
            }
        }
        if (pending) {
            if (t >= lock_at) {
                audio_engine_v2_set_anchor(&engine, anchor_rtp, anchor_ns, 0);
                pending = false;
            } else if (!engine.clock_map.valid) {
                audio_engine_v2_wait_for_anchor(&engine, s_now_us);
            }
        }
        if (playing && t >= next_render) {
            next_render += (double)SPF / RATE;
            const int64_t play_ns = (int64_t)s_now_us * 1000 + OUTPUT_LATENCY_NS +
                                    (engine.clock_map.valid ? offset_ns : 0);
            audio_engine_v2_render(&engine, play_ns, out, SPF);
            bool loud = false;
            for (size_t k = 0; k < SPF * 2; k++) loud = loud || out[k] != 0;
            if (loud) { sounding++; if (first_sound < 0) first_sound = t - first_audio; }
            else silent++;
        }
        if (playing && t - first_audio >= next_report) {
            printf("  t=%3.0f s accepted=%ld rejected=%ld playing=%d buffer_ms=%zu\n",
                   next_report, accepted, rejected,
                   engine.scheduler.state == AUDIO_SCHED_PLAYING,
                   audio_timeline_count(&engine.timeline) * SPF * 1000 / RATE);
            next_report += next_report < 10 ? 5.0 : 10.0;
        }
    }
    printf("  first sound %.2f s after the first packet; blocks with sound %ld, silent %ld\n",
           first_sound, sounding, silent);
    return 0;
}
