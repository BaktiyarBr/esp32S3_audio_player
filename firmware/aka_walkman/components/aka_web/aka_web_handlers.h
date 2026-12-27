// The parts of the server. Every request has passed aka_web_admit() when one of
// these gets it: anything but GET, HEAD, OPTIONS and PROPFIND counted as a
// change. Each answers and returns what an esp_http_server handler returns.
#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "esp_http_server.h"

#define AKA_WEB_FILES_PREFIX "/api/files/"
#define AKA_WEB_UPDATE_PREFIX "/api/update"
#define AKA_WEB_DAV_PREFIX "/dav"

esp_err_t aka_web_api_handle(httpd_req_t *req);    // status, settings, eq
esp_err_t aka_web_files_handle(httpd_req_t *req);  // below AKA_WEB_FILES_PREFIX
esp_err_t aka_web_update_handle(httpd_req_t *req); // AKA_WEB_UPDATE_PREFIX
esp_err_t aka_web_dav_handle(httpd_req_t *req);    // AKA_WEB_DAV_PREFIX
esp_err_t aka_web_static_handle(httpd_req_t *req); // the pages

// Whether an update is being installed: nothing may change /sdcard/update then.
bool aka_web_update_installing(void);
