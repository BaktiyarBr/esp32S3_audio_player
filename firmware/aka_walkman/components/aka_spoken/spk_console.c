// The console commands speed, chapters and skip. Plain C, tested on the host.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

#include "aka_console.h"
#include "aka_session.h"
#include "aka_spoken.h"
#include "spk_console.h"

#define MS_PER_S 1000
#define S_PER_MIN 60
#define MIN_PER_H 60
#define SKIP_MAX_S 86400

void spk_console_speed_text(float speed, char *out, size_t size)
{
    const int hundredths = (int)(speed * 100 + 0.5f);
    snprintf(out, size, hundredths % 10 == 0 ? "%.1f" : "%.2f", (double)speed);
}

static void print_speed(void)
{
    char text[8];
    spk_console_speed_text(aka_spoken_speed(), text, sizeof(text));
    printf("speed: %s\n", text);
}

static bool playing(void)
{
    aka_session_info_t info;
    return aka_session_info(&info) == ESP_OK && info.state != AKA_SESSION_STOPPED;
}

static esp_err_t cmd_speed(int argc, char **argv)
{
    if (argc == 1) {
        if (aka_spoken_speed_available()) {
            print_speed();
        } else {
            printf("speed: unavailable\n");
        }
        printf("speed: cpu_pct=%u\n", aka_spoken_cpu_pct());
        return ESP_OK;
    }
    char *end = NULL;
    const float speed = argc == 2 ? strtof(argv[1], &end) : 0;
    const esp_err_t err = end != NULL && end != argv[1] && *end == '\0'
                              ? aka_spoken_set_speed(speed)
                              : ESP_ERR_INVALID_ARG;
    if (err == ESP_ERR_NOT_SUPPORTED) {
        printf("speed: unavailable\n");
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return aka_console_fail("usage: speed [0.75|1.0|1.25|1.5|1.75|2.0]");
    }
    print_speed();
    return ESP_OK;
}

static esp_err_t cmd_chapters(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        return aka_console_fail("usage: chapters");
    }
    if (!playing()) {
        return aka_console_fail("not playing");
    }
    const size_t count = aka_spoken_chapters();
    if (count == 0) {
        printf("chapters: none\n");
    }
    const int now = aka_spoken_chapter_now();
    aka_spoken_chapter_t chapter;
    for (size_t i = 0; i < count && aka_spoken_chapter_get(i, &chapter); i++) {
        const unsigned s = chapter.start_ms / MS_PER_S;
        printf("chapter: %u%s %u:%02u:%02u %s\n", (unsigned)i + 1, (int)i == now ? "*" : "",
               s / S_PER_MIN / MIN_PER_H, s / S_PER_MIN % MIN_PER_H, s % S_PER_MIN,
               chapter.title);
    }
    return ESP_OK;
}

static esp_err_t cmd_skip(int argc, char **argv)
{
    char *end = NULL;
    errno = 0;
    const long seconds = argc == 2 ? strtol(argv[1], &end, 10) : 0;
    if (end == NULL || end == argv[1] || *end != '\0' || errno != 0 || seconds < -SKIP_MAX_S
        || seconds > SKIP_MAX_S) {
        return aka_console_fail("usage: skip <sec>");
    }
    const esp_err_t err = aka_spoken_skip((int)seconds);
    if (err == ESP_ERR_INVALID_STATE) {
        return aka_console_fail("not playing");
    }
    return err;
}

AKA_CONSOLE_CMD(speed, "speed [x]: speed of spoken files, 0.75 to 2.0", cmd_speed);
AKA_CONSOLE_CMD(chapters, "chapters: of the spoken file that plays", cmd_chapters);
AKA_CONSOLE_CMD(skip, "skip <sec>: forward, or back if negative", cmd_skip);
