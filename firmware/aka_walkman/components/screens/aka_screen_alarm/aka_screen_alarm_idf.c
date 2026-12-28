// What the alarm and sleep screens need from the board.
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_module.h"
#include "aka_screen_alarm_priv.h"
#include "aka_settings.h"
#include "esp_heap_caps.h"
#include "sdkconfig.h"

#if CONFIG_AKA_STREAM
#include "aka_radio.h"
#endif

#define PLAYLIST_DIR "/sdcard/Playlists"
#define MODULE_PRIORITY 330 // after the clock

void *aka_screen_alarm_port_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_screen_alarm_port_free(void *memory)
{
    heap_caps_free(memory);
}

static size_t add_stations(aka_screen_source_t *out, size_t count, size_t max)
{
#if CONFIG_AKA_STREAM
    aka_station_t *stations =
        aka_screen_alarm_port_alloc(AKA_RADIO_STATIONS_MAX * sizeof(*stations));
    if (stations == NULL) {
        return count;
    }
    const size_t found = aka_stations_load(AKA_RADIO_STATIONS_FILE, stations,
                                           AKA_RADIO_STATIONS_MAX);
    for (size_t i = 0; i < found && count < max; i++) {
        snprintf(out[count++], AKA_CLOCK_SOURCE_MAX, "radio:%s", stations[i].name);
    }
    aka_screen_alarm_port_free(stations);
#endif
    return count;
}

static size_t add_playlists(aka_screen_source_t *out, size_t count, size_t max)
{
    DIR *dir = opendir(PLAYLIST_DIR);
    for (struct dirent *entry; dir != NULL && count < max && (entry = readdir(dir)) != NULL;) {
        const char *dot = strrchr(entry->d_name, '.');
        if (entry->d_name[0] != '.' && dot != NULL
            && (strcasecmp(dot, ".m3u8") == 0 || strcasecmp(dot, ".m3u") == 0)) {
            const int length = snprintf(out[count], AKA_CLOCK_SOURCE_MAX, "%s/%s", PLAYLIST_DIR,
                                        entry->d_name);
            count += length > 0 && length < AKA_CLOCK_SOURCE_MAX ? 1 : 0;
        }
    }
    if (dir != NULL) {
        closedir(dir);
    }
    return count;
}

// The folder of the track that was played last.
static size_t add_folder(aka_screen_source_t *out, size_t count, size_t max)
{
    char *path = aka_screen_alarm_port_alloc(AKA_SETTING_TEXT_MAX);
    if (path != NULL && count < max
        && aka_settings_get_str("path", path, AKA_SETTING_TEXT_MAX) == ESP_OK) {
        char *slash = strrchr(path, '/');
        if (slash != NULL && slash > path + strlen("/sdcard")
            && slash - path < AKA_CLOCK_SOURCE_MAX) {
            *slash = '\0';
            snprintf(out[count++], AKA_CLOCK_SOURCE_MAX, "%.*s", AKA_CLOCK_SOURCE_MAX - 1, path);
        }
    }
    aka_screen_alarm_port_free(path);
    return count;
}

size_t aka_screen_alarm_port_sources(aka_screen_source_t *out, size_t max)
{
    size_t count = 0;
    if (max > 0) {
        snprintf(out[count++], AKA_CLOCK_SOURCE_MAX, "last");
    }
    count = add_folder(out, count, max);
    count = add_stations(out, count, max);
    return add_playlists(out, count, max);
}

void aka_screen_alarm_port_zone(char *out, size_t size)
{
    if (aka_settings_get_str("tz", out, size) != ESP_OK) {
        snprintf(out, size, "UTC0");
    }
}

esp_err_t aka_screen_alarm_port_set_zone(const char *zone)
{
    return aka_settings_set_str("tz", zone);
}

static int setting(const char *key)
{
    int32_t value = 0;
    return aka_settings_get_int(key, &value) == ESP_OK ? (int)value : 0;
}

int aka_screen_alarm_port_auto_off_min(void)
{
    return setting("autooff");
}

bool aka_screen_alarm_port_sleep_power_off(void)
{
    return setting("sleep_pwroff") != 0;
}

esp_err_t aka_screen_alarm_port_set_sleep_power_off(bool on)
{
    return aka_settings_set_int("sleep_pwroff", on);
}

static void on_clock(void)
{
    aka_screen_alarm_changed();
    aka_screen_alarm_close_ring();
}

static esp_err_t screen_init(void)
{
    aka_clock_set_listener(on_clock);
    return ESP_OK;
}

AKA_MODULE(screen_alarm, screen_init, MODULE_PRIORITY);
