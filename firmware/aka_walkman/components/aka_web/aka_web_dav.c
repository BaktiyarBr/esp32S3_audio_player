// WebDAV (RFC 4918, class 1: no locks) for the card at /dav/.
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "aka_web_davxml.h"
#include "aka_web_handlers.h"
#include "aka_web_http.h"
#include "aka_web_server.h"
#include "aka_web_transfer.h"
#include "esp_vfs_fat.h"

#define ALLOWED "OPTIONS, PROPFIND, GET, HEAD, PUT, DELETE, MKCOL, MOVE, COPY"
#define XML_TYPE "application/xml; charset=utf-8"
#define RESPONSE_BYTES 3584 // one entry: the longest path, escaped, and the rest
#define DESTINATION_BYTES (AKA_WEB_URI_BYTES + 80)
#define HOST_BYTES 64
#define SHORT_BYTES 16

static char path[AKA_WEB_PATH_MAX]; // the server has one task
static char other[AKA_WEB_PATH_MAX];
static char response[RESPONSE_BYTES];

static esp_err_t done(httpd_req_t *req, const char *status)
{
    return aka_web_reply(req, status, NULL, NULL);
}

static esp_err_t options(httpd_req_t *req)
{
    if (httpd_resp_set_hdr(req, "DAV", "1") != ESP_OK
        || httpd_resp_set_hdr(req, "Allow", ALLOWED) != ESP_OK
        || httpd_resp_set_hdr(req, "MS-Author-Via", "DAV") != ESP_OK) {
        return ESP_FAIL;
    }
    return done(req, "200 OK");
}

static esp_err_t not_allowed(httpd_req_t *req)
{
    if (httpd_resp_set_hdr(req, "Allow", ALLOWED) != ESP_OK) {
        return ESP_FAIL;
    }
    return aka_web_error(req, "405 Method Not Allowed", "not supported");
}

// ---------------- PROPFIND ----------------

static esp_err_t send_item(httpd_req_t *req, const char *at, bool quota)
{
    struct stat info;
    const bool root = aka_web_path_is_root(at);
    // The card itself has no entry to look at.
    if (root) {
        info = (struct stat){.st_mode = S_IFDIR};
    } else if (stat(at, &info) != 0) {
        return ESP_OK; // gone meanwhile
    }
    aka_web_dav_item_t item = {
        .path = at,
        .folder = S_ISDIR(info.st_mode),
        .bytes = (uint32_t)info.st_size,
        .modified = info.st_mtime,
    };
    uint64_t total = 0;
    if (quota && esp_vfs_fat_info(AKA_WEB_ROOT, &total, &item.unused) == ESP_OK) {
        item.quota = true;
        item.used = total - item.unused;
    }
    return aka_web_dav_response(&item, response, sizeof(response))
               ? httpd_resp_sendstr_chunk(req, response)
               : ESP_OK; // a name too long to show
}

static esp_err_t send_children(httpd_req_t *req, DIR *folder)
{
    esp_err_t err = ESP_OK;
    struct dirent *found;
    while (err == ESP_OK && !aka_web_server_stopping() && (found = readdir(folder)) != NULL) {
        const bool own = aka_web_path_is_root(path) && strcasecmp(found->d_name, ".aka") == 0;
        const int len = snprintf(other, sizeof(other), "%s/%s", path, found->d_name);
        if (!own && len < (int)sizeof(other)) {
            err = send_item(req, other, false);
        }
    }
    return err;
}

static esp_err_t propfind(httpd_req_t *req)
{
    char depth[SHORT_BYTES];
    if (aka_web_header(req, "Depth", depth, sizeof(depth)) && strcmp(depth, "0") != 0
        && strcmp(depth, "1") != 0) {
        return aka_web_error(req, "403 Forbidden", "only depth 0 and 1");
    }
    struct stat info = {.st_mode = S_IFDIR};
    if (!aka_web_path_is_root(path) && stat(path, &info) != 0) {
        return aka_web_fs_error(req, AKA_WEB_FS_NOT_FOUND);
    }
    DIR *folder = NULL;
    if (S_ISDIR(info.st_mode) && strcmp(depth, "0") != 0) {
        folder = opendir(path);
        if (folder == NULL) {
            return aka_web_fs_error(req, AKA_WEB_FS_ERROR);
        }
    }
    // Which properties were asked for does not matter: the answer has them all.
    if (!aka_web_discard(req)) {
        if (folder != NULL) {
            closedir(folder);
        }
        return ESP_FAIL;
    }
    aka_web_headers(req);
    esp_err_t err = httpd_resp_set_status(req, "207 Multi-Status");
    err = err == ESP_OK ? httpd_resp_set_type(req, XML_TYPE) : err;
    err = err == ESP_OK
              ? httpd_resp_sendstr_chunk(req, "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
                                              "<D:multistatus xmlns:D=\"DAV:\">")
              : err;
    err = err == ESP_OK ? send_item(req, path, S_ISDIR(info.st_mode)) : err;
    if (folder != NULL) {
        err = err == ESP_OK ? send_children(req, folder) : err;
        closedir(folder);
    }
    err = err == ESP_OK ? httpd_resp_sendstr_chunk(req, "</D:multistatus>") : err;
    return err == ESP_OK ? httpd_resp_sendstr_chunk(req, NULL) : err;
}

// ---------------- changes ----------------

// Whether an update under way or the file that is heard keeps `at` as it is.
static const char *held(const char *at)
{
    if (aka_web_playing(at)) {
        return "that file is playing";
    }
    if (aka_web_update_installing()
        && (aka_web_path_within(AKA_WEB_ROOT "/update", at)
            || aka_web_path_within(at, AKA_WEB_ROOT "/update"))) {
        return "an update is being installed";
    }
    return NULL;
}

static esp_err_t changed(httpd_req_t *req, aka_web_fs_t why, const char *status)
{
    if (why != AKA_WEB_FS_OK) {
        return aka_web_fs_error(req, why);
    }
    aka_web_server_files_changed();
    return done(req, status);
}

static esp_err_t put(httpd_req_t *req)
{
    bool created = false;
    esp_err_t result = ESP_OK;
    const char *why = held(path);
    if (why != NULL) {
        return aka_web_error(req, "409 Conflict", why);
    }
    if (!aka_web_receive(req, path, &created, &result)) {
        return result;
    }
    return done(req, created ? "201 Created" : "204 No Content");
}

static esp_err_t remove_it(httpd_req_t *req)
{
    const char *why = held(path);
    return why != NULL ? aka_web_error(req, "409 Conflict", why)
                       : changed(req, aka_web_fs_delete(path), "204 No Content");
}

static esp_err_t mkcol(httpd_req_t *req)
{
    if (req->content_len != 0) {
        return aka_web_error(req, "415 Unsupported Media Type", "no body expected");
    }
    const aka_web_fs_t why = aka_web_fs_mkdir(path);
    if (why == AKA_WEB_FS_EXISTS) {
        return not_allowed(req);
    }
    return changed(req, why, "201 Created");
}

// The place named by the Destination header. false: answered.
static bool destination(httpd_req_t *req, esp_err_t *result)
{
    static char header[DESTINATION_BYTES];
    char host[HOST_BYTES];
    aka_web_path_t made = AKA_WEB_PATH_BAD;
    (void)aka_web_header(req, "Host", host, sizeof(host));
    if (!aka_web_header(req, "Destination", header, sizeof(header))
        || !aka_web_dav_destination(header, host, other, &made)) {
        *result = aka_web_error(req, "400 Bad Request", "bad destination");
        return false;
    }
    if (made != AKA_WEB_PATH_OK) {
        *result = made == AKA_WEB_PATH_FORBIDDEN
                      ? aka_web_error(req, "403 Forbidden", "not allowed")
                      : aka_web_error(req, "400 Bad Request", "bad file name");
        return false;
    }
    return aka_web_spelled(req, other, result);
}

static esp_err_t move_or_copy(httpd_req_t *req, bool move)
{
    esp_err_t result = ESP_OK;
    if (!destination(req, &result)) {
        return result;
    }
    const char *why = held(other);
    why = why == NULL && move ? held(path) : why;
    if (why != NULL) {
        return aka_web_error(req, "409 Conflict", why);
    }
    char overwrite[SHORT_BYTES];
    const bool may = !aka_web_header(req, "Overwrite", overwrite, sizeof(overwrite))
                     || strcasecmp(overwrite, "F") != 0;
    bool created = false;
    aka_web_fs_t outcome;
    if (move) {
        outcome = aka_web_fs_move(path, other, may, &created);
    } else {
        char depth[SHORT_BYTES];
        const bool shallow = aka_web_header(req, "Depth", depth, sizeof(depth))
                             && strcmp(depth, "0") == 0;
        outcome = aka_web_copy(path, other, may, shallow, &created);
    }
    if (outcome == AKA_WEB_FS_EXISTS) {
        return aka_web_error(req, "412 Precondition Failed", "already exists");
    }
    return changed(req, outcome, created ? "201 Created" : "204 No Content");
}

esp_err_t aka_web_dav_handle(httpd_req_t *req)
{
    if (req->method == HTTP_OPTIONS) {
        return options(req);
    }
    esp_err_t result = ESP_OK;
    if (!aka_web_uri_path(req, strlen(AKA_WEB_DAV_PREFIX), path, &result)) {
        return result;
    }
    switch (req->method) {
    case HTTP_PROPFIND:
        return propfind(req);
    case HTTP_GET:
    case HTTP_HEAD:
        return aka_web_path_is_root(path)
                   ? not_allowed(req)
                   : aka_web_send_file(req, path, req->method == HTTP_HEAD);
    case HTTP_PUT:
        return put(req);
    case HTTP_DELETE:
        return remove_it(req);
    case HTTP_MKCOL:
        return mkcol(req);
    case HTTP_MOVE:
        return move_or_copy(req, true);
    case HTTP_COPY:
        return move_or_copy(req, false);
    default:
        return not_allowed(req);
    }
}
