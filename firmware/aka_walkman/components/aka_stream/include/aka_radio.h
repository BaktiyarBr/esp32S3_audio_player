// Internet radio: the station list on the card and what plays it. The radio is
// the mode "netclient:radio" (aka_mode.h); playing asks for that mode. It has
// its own session ("radio") with the station's title.
//
// Every call may come from any task with a stack of 4 KB or more. The play
// calls only ask; what comes of it is logged (tag "radio") and, if it fails,
// shown on the display.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "aka_stream.h"
#include "esp_err.h"

#define AKA_RADIO_MODE "netclient:radio"
#define AKA_RADIO_STATIONS_FILE "/sdcard/.aka/stations.m3u"
#define AKA_RADIO_STATIONS_MAX 100

typedef struct {
    char name[AKA_STREAM_NAME_MAX];
    char url[AKA_STREAM_URL_MAX];
    bool favourite;
} aka_station_t;

// The stations of the list at `path`, in the file's order. Returns how many of
// the `max` places are filled; 0 also without a card or a list.
size_t aka_stations_load(const char *path, aka_station_t *stations, size_t max);
// ESP_ERR_INVALID_ARG: not an http(s) address, or no name. ESP_ERR_NO_MEM: the
// list is full. ESP_FAIL: not written.
esp_err_t aka_stations_add(const char *path, const char *name, const char *url);
// Entry `index`, from 0. ESP_ERR_NOT_FOUND, ESP_FAIL. Removing the last one
// removes the file.
esp_err_t aka_stations_remove(const char *path, size_t index);
esp_err_t aka_stations_set_favourite(const char *path, size_t index, bool favourite);

// Plays station `index` of the list on the card. ESP_ERR_NOT_FOUND: no such
// mode. ESP_ERR_NO_MEM.
esp_err_t aka_radio_play(size_t index);
esp_err_t aka_radio_stop(void);
// The station that was asked for last and not stopped, or -1.
int aka_radio_current(void);
