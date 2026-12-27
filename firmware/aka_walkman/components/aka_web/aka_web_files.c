// The file API of the Files page.
//   GET  list?path=<encoded>          a folder
//   PUT  upload/<encoded path>        a file, sent as it is (POST too)
//   POST mkdir  {"path":...}
//   POST rename {"from":...,"to":...}
//   POST delete {"path":...}
#include <dirent.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "aka_web_handlers.h"
#include "aka_web_http.h"
#include "aka_web_json.h"
#include "aka_web_server.h"
#include "aka_web_transfer.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"

#define BODY_BYTES 4096 // two paths, escaped
#define QUERY_BYTES AKA_WEB_URI_BYTES
#define NAME_JSON_BYTES (6 * AKA_WEB_NAME_MAX + 1)
#define ENTRY_BYTES (NAME_JSON_BYTES + 96)

static char body[BODY_BYTES]; // the server has one task
static char entry_json[ENTRY_BYTES];
static char name_json[NAME_JSON_BYTES];
static char path[AKA_WEB_PATH_MAX];
static char other[AKA_WEB_PATH_MAX];

static esp_err_t ok(httpd_req_t *req)
{
    return aka_web_reply(req, "200 OK", AKA_WEB_JSON_TYPE, "{\"ok\":true}");
}

// ---------------- list ----------------

// The folder of "?path=...", the card itself without it.
static bool queried_path(httpd_req_t *req, esp_err_t *result)
{
    static char query[QUERY_BYTES];
    static char raw[QUERY_BYTES];
    static char decoded[AKA_WEB_PATH_MAX];
    raw[0] = '\0';
    const esp_err_t got = httpd_req_get_url_query_str(req, query, sizeof(query));
    if (got == ESP_OK) {
        const esp_err_t value = httpd_query_key_value(query, "path", raw, sizeof(raw));
        if (value != ESP_OK && value != ESP_ERR_NOT_FOUND) {
            *result = aka_web_error(req, "400 Bad Request", "bad file name");
            return false;
        }
    } else if (got != ESP_ERR_NOT_FOUND) {
        *result = aka_web_error(req, "400 Bad Request", "bad file name");
        return false;
    }
    if (!aka_web_url_decode(raw, strlen(raw), decoded, sizeof(decoded))) {
        *result = aka_web_error(req, "400 Bad Request", "bad file name");
        return false;
    }
    return aka_web_json_path(req, decoded, path, result);
}

// One entry of `path`, "" for one that is not shown.
static bool format_entry(const char *name, bool first)
{
    const size_t len = strlen(path);
    if (snprintf(other, sizeof(other), "%s/%s", path, name) >= (int)sizeof(other)) {
        return false;
    }
    struct stat info;
    // At the top, the player's own folder is not part of the card's files.
    if ((aka_web_path_is_root(path) && strcasecmp(name, ".aka") == 0) || len == 0
        || stat(other, &info) != 0 || !aka_web_json_escape(name, name_json, sizeof(name_json))) {
        return false;
    }
    const bool folder = S_ISDIR(info.st_mode);
    snprintf(entry_json, sizeof(entry_json),
             "%s{\"name\":\"%s\",\"dir\":%s,\"size\":%" PRIu32 ",\"mtime\":%lld}",
             first ? "" : ",", name_json, folder ? "true" : "false",
             folder ? 0 : (uint32_t)info.st_size, (long long)info.st_mtime);
    return true;
}

static esp_err_t send_list(httpd_req_t *req, DIR *folder)
{
    uint64_t total = 0;
    uint64_t unused = 0;
    if (esp_vfs_fat_info(AKA_WEB_ROOT, &total, &unused) != ESP_OK) {
        total = 0;
        unused = 0;
    }
    aka_web_headers(req);
    esp_err_t err = httpd_resp_set_type(req, AKA_WEB_JSON_TYPE);
    if (!aka_web_json_escape(aka_web_path_rel(path), name_json, sizeof(name_json))) {
        name_json[0] = '\0';
    }
    snprintf(entry_json, sizeof(entry_json),
             "{\"path\":\"%s\",\"total\":%" PRIu64 ",\"free\":%" PRIu64 ",\"entries\":[",
             name_json, total, unused);
    err = err == ESP_OK ? httpd_resp_sendstr_chunk(req, entry_json) : err;
    bool first = true;
    struct dirent *found;
    while (err == ESP_OK && !aka_web_server_stopping() && (found = readdir(folder)) != NULL) {
        if (format_entry(found->d_name, first)) {
            err = httpd_resp_sendstr_chunk(req, entry_json);
            first = false;
        }
    }
    err = err == ESP_OK ? httpd_resp_sendstr_chunk(req, "]}") : err;
    return err == ESP_OK ? httpd_resp_sendstr_chunk(req, NULL) : err;
}

static esp_err_t list(httpd_req_t *req)
{
    esp_err_t result = ESP_OK;
    if (!queried_path(req, &result)) {
        return result;
    }
    DIR *folder = opendir(path);
    if (folder == NULL) {
        return aka_web_fs_error(req, AKA_WEB_FS_NOT_FOUND);
    }
    result = send_list(req, folder);
    closedir(folder);
    return result;
}

// ---------------- changes ----------------

static esp_err_t upload(httpd_req_t *req, size_t prefix)
{
    esp_err_t result = ESP_OK;
    bool created = false;
    if (!aka_web_uri_path(req, prefix, path, &result)) {
        return result;
    }
    if (aka_web_update_installing() && aka_web_path_within(path, AKA_WEB_ROOT "/update")) {
        return aka_web_error(req, "409 Conflict", "an update is being installed");
    }
    if (!aka_web_receive(req, path, &created, &result)) {
        return result;
    }
    return aka_web_reply(req, created ? "201 Created" : "200 OK", AKA_WEB_JSON_TYPE,
                         "{\"ok\":true}");
}

// The path of member `key` of the body.
static bool body_path(httpd_req_t *req, const char *key, char out[AKA_WEB_PATH_MAX],
                      esp_err_t *result)
{
    static aka_web_json_member_t member;
    if (!aka_web_json_find(body, key, &member) || member.type != AKA_WEB_JSON_STRING) {
        *result = aka_web_error(req, "400 Bad Request", "path missing");
        return false;
    }
    return aka_web_json_path(req, member.value, out, result);
}

// Whether the folder or file may be moved away or removed now.
static bool may_go(httpd_req_t *req, const char *gone, esp_err_t *result)
{
    if (aka_web_playing(gone)) {
        *result = aka_web_error(req, "409 Conflict", "that file is playing");
        return false;
    }
    if (aka_web_update_installing()
        && (aka_web_path_within(AKA_WEB_ROOT "/update", gone)
            || aka_web_path_within(gone, AKA_WEB_ROOT "/update"))) {
        *result = aka_web_error(req, "409 Conflict", "an update is being installed");
        return false;
    }
    return true;
}

static esp_err_t finished(httpd_req_t *req, aka_web_fs_t done)
{
    if (done != AKA_WEB_FS_OK) {
        return aka_web_fs_error(req, done);
    }
    aka_web_server_files_changed();
    return ok(req);
}

static esp_err_t change(httpd_req_t *req, const char *what)
{
    esp_err_t result = ESP_OK;
    if (!aka_web_body(req, body, sizeof(body))) {
        return aka_web_error(req, "400 Bad Request", "bad request");
    }
    if (strcmp(what, "mkdir") == 0) {
        return body_path(req, "path", path, &result) ? finished(req, aka_web_fs_mkdir(path))
                                                     : result;
    }
    if (strcmp(what, "delete") == 0) {
        return body_path(req, "path", path, &result) && may_go(req, path, &result)
                   ? finished(req, aka_web_fs_delete(path))
                   : result;
    }
    bool created = false;
    return body_path(req, "from", path, &result) && body_path(req, "to", other, &result)
                   && may_go(req, path, &result) && may_go(req, other, &result)
               ? finished(req, aka_web_fs_move(path, other, false, &created))
               : result;
}

esp_err_t aka_web_files_handle(httpd_req_t *req)
{
    const char *rest = req->uri + strlen(AKA_WEB_FILES_PREFIX);
    const size_t word = strcspn(rest, "/?");
    if (req->method == HTTP_GET && word == 4 && strncmp(rest, "list", word) == 0) {
        return list(req);
    }
    if ((req->method == HTTP_PUT || req->method == HTTP_POST)
        && strncmp(rest, "upload/", 7) == 0) {
        return upload(req, strlen(AKA_WEB_FILES_PREFIX) + 7);
    }
    static const char *const CHANGES[] = {"mkdir", "rename", "delete"};
    for (size_t i = 0; i < sizeof(CHANGES) / sizeof(CHANGES[0]); i++) {
        if (req->method == HTTP_POST && strcmp(rest, CHANGES[i]) == 0) {
            return change(req, CHANGES[i]);
        }
    }
    return aka_web_error(req, "404 Not Found", "not found");
}
