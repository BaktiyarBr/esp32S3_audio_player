// A file's bytes to and from the card, for the file API, WebDAV and the update
// page. From the server task only.
#pragma once

#include <stdbool.h>

#include "aka_web_store.h"
#include "esp_err.h"
#include "esp_http_server.h"

// Receives the request body into the card file `path` in pieces of
// AKA_WEB_CHUNK_BYTES, or of AKA_WEB_CHUNK_BIG_BYTES while internal memory is
// plentiful. A transfer that breaks off leaves nothing behind, and an old file
// of that name as it was. false: it did not, and the answer has been sent; the
// handler returns `*result`. On true nothing has been answered yet.
bool aka_web_receive(httpd_req_t *req, const char *path, bool *created, esp_err_t *result);

// aka_web_fs_copy() with a buffer of its own.
aka_web_fs_t aka_web_copy(const char *from, const char *to, bool overwrite, bool shallow,
                          bool *created);

// Answers with the file `path`, or with its headers only for `head`.
esp_err_t aka_web_send_file(httpd_req_t *req, const char *path, bool head);
