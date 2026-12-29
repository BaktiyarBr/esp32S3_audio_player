// The string table. The loaded language is filled once at boot and only read
// after that. Plain C, tested on the host.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_str.h"

#define LOADED_MAX 96
#define LINE_BYTES 128

typedef struct {
    const char *key;
    const char *text;
} entry_t;

static const entry_t ENGLISH[] = {
    {"settings.title", "SETTINGS"},
    {"settings.look", "Look"},
    {"settings.motion", "Motion"},
    {"settings.volume", "Volume"},
    {"settings.eq", "EQ"},
    {"settings.gain", "Gain"},
    {"settings.rg", "ReplayGain"},
    {"settings.backlight", "Backlight"},
    {"settings.contrast", "Contrast"},
    {"settings.autooff", "Auto-off"},
    {"settings.resume", "Resume"},
    {"settings.gapless", "Gapless"},
    {"settings.about", "About"},
    {"settings.reset", "Factory reset"},
    {"settings.confirm", "Reset all?\nFactory reset"},
    {"settings.failed", "Not saved"},
    {"settings.reset_failed", "Reset failed"},
    {"settings.menu", "Settings"},
    {"value.cassette", "Cassette"},
    {"value.loud", "Loud type"},
    {"value.auto", "Auto"},
    {"value.on", "On"},
    {"value.off", "Off"},
    {"value.low", "Low"},
    {"value.mid", "Mid"},
    {"value.high", "High"},
    {"value.rg_track", "Trk"},
    {"value.rg_album", "Alb"},
    {"value.minutes", "m"},
    {"eq.flat", "Flat"},
    {"eq.warm", "Warm"},
    {"eq.bass", "Bass+"},
    {"eq.vocal", "Vocal"},
    {"eq.custom", "Custom"},
    {"about.title", "ABOUT"},
    {"about.name", "aka walkman"},
    {"about.firmware", "Firmware"},
    {"about.idf", "ESP-IDF"},
};

static entry_t loaded[LOADED_MAX];
static int loaded_count;

static const char *find(const entry_t *entries, size_t count, const char *key)
{
    for (size_t i = 0; i < count; i++) {
        if (strcmp(entries[i].key, key) == 0) {
            return entries[i].text;
        }
    }
    return NULL;
}

const char *aka_str(const char *key)
{
    if (key == NULL) {
        return "";
    }
    const char *text = find(loaded, (size_t)loaded_count, key);
    if (text == NULL) {
        text = find(ENGLISH, sizeof(ENGLISH) / sizeof(ENGLISH[0]), key);
    }
    return text != NULL ? text : key;
}

// Adds "key=text"; lines without '=', empty ones and '#' comments do nothing.
static void add_line(char *line)
{
    line[strcspn(line, "\r\n")] = '\0';
    char *equals = strchr(line, '=');
    if (line[0] == '#' || equals == NULL || equals == line || loaded_count >= LOADED_MAX) {
        return;
    }
    *equals = '\0';
    char *key = strdup(line);
    char *text = strdup(equals + 1);
    if (key == NULL || text == NULL) {
        free(key);
        free(text);
        return;
    }
    loaded[loaded_count++] = (entry_t){.key = key, .text = text};
}

int aka_str_load(const char *path)
{
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return -1;
    }
    char line[LINE_BYTES];
    while (fgets(line, sizeof(line), file) != NULL) {
        add_line(line);
    }
    fclose(file);
    return loaded_count;
}
