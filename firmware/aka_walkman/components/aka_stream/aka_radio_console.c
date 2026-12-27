// The `radio` command.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "aka_radio_core.h"

#define RADIO_USAGE "usage: radio list|play <n>|stop|add <name> <url>|remove <n>"

static aka_station_t *load(size_t *count)
{
    aka_station_t *list = aka_radio_port_alloc(AKA_RADIO_STATIONS_MAX * sizeof(*list));
    *count = list != NULL ? aka_stations_load(AKA_RADIO_STATIONS_FILE, list,
                                              AKA_RADIO_STATIONS_MAX)
                          : 0;
    return list;
}

static esp_err_t list(void)
{
    size_t count = 0;
    aka_station_t *stations = load(&count);
    if (stations == NULL) {
        return ESP_ERR_NO_MEM;
    }
    for (size_t i = 0; i < count; i++) {
        printf("radio: n=%u name=%s url=%s%s\n", (unsigned)i, stations[i].name, stations[i].url,
               stations[i].favourite ? " fav=1" : "");
    }
    if (count == 0) {
        printf("radio: no station\n");
    }
    aka_radio_port_free(stations);
    return ESP_OK;
}

// The number of an entry that is in the list, or -1.
static long entry(const char *text)
{
    char *end = NULL;
    const long number = strtol(text, &end, 10);
    size_t count = 0;
    aka_station_t *stations = load(&count);
    aka_radio_port_free(stations);
    return end != text && *end == '\0' && number >= 0 && (size_t)number < count ? number : -1;
}

static esp_err_t add(const char *name, const char *url)
{
    const esp_err_t err = aka_stations_add(AKA_RADIO_STATIONS_FILE, name, url);
    if (err == ESP_ERR_INVALID_ARG) {
        return aka_console_fail("bad name or url");
    }
    if (err != ESP_OK) {
        return aka_console_fail(err == ESP_ERR_NO_MEM ? "list full" : "not saved");
    }
    return ESP_OK;
}

static esp_err_t cmd_radio(int argc, char **argv)
{
    const char *verb = argc >= 2 ? argv[1] : "";
    if (strcmp(verb, "list") == 0 && argc == 2) {
        return list();
    }
    if (strcmp(verb, "stop") == 0 && argc == 2) {
        return aka_radio_stop();
    }
    if (strcmp(verb, "add") == 0 && argc == 4) {
        return add(argv[2], argv[3]);
    }
    const bool play = strcmp(verb, "play") == 0;
    if ((play || strcmp(verb, "remove") == 0) && argc == 3) {
        const long number = entry(argv[2]);
        if (number < 0) {
            return aka_console_fail("no such station");
        }
        if (play) {
            return aka_radio_play((size_t)number);
        }
        const esp_err_t err = aka_stations_remove(AKA_RADIO_STATIONS_FILE, (size_t)number);
        return err == ESP_OK ? ESP_OK : aka_console_fail("not removed");
    }
    return aka_console_fail(RADIO_USAGE);
}

AKA_CONSOLE_CMD(radio, "internet radio: list, play, stop, add, remove", cmd_radio);
