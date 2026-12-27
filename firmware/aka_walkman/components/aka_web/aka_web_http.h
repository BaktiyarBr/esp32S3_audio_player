// What every handler uses: the access check, the answers and the request body.
// All handlers run in the one server task, one request at a time.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_web_path.h"
#include "aka_web_store.h"
#include "esp_err.h"
#include "esp_http_server.h"
#include "sdkconfig.h"

#define AKA_WEB_TAG "web"
// Of a transfer to or from the card. The bigger one, only while internal memory
// is plentiful (nothing playing): it makes an upload faster.
#define AKA_WEB_CHUNK_BYTES 4096
#define AKA_WEB_CHUNK_BIG_BYTES 16384
#define AKA_WEB_URI_BYTES CONFIG_HTTPD_MAX_URI_LEN

#define AKA_WEB_JSON_TYPE "application/json"

// Before anything else is done with a request.
void aka_web_begin(httpd_req_t *req);

// Whether the request may go on. If not, the answer has been sent and the
// handler returns `*result`. `write`: the request changes something.
bool aka_web_admit(httpd_req_t *req, bool write, esp_err_t *result);

// A header's value; false if there is none. One that does not fit reads as "?",
// which is no sound value of any header.
bool aka_web_header(httpd_req_t *req, const char *name, char *out, size_t size);

// Sets the headers every answer carries; before anything is sent.
void aka_web_headers(httpd_req_t *req);
// An answer with a status line such as "200 OK". `body` may be NULL.
esp_err_t aka_web_reply(httpd_req_t *req, const char *status, const char *type, const char *body);
// {"error":"<text>"} with a status. Also throws the request body away; returns
// what the handler returns.
esp_err_t aka_web_error(httpd_req_t *req, const char *status, const char *text);
// The same for what a card operation returned.
esp_err_t aka_web_fs_error(httpd_req_t *req, aka_web_fs_t why);

// Reads away a body nobody wants. false if it is too long for that: the handler
// then returns ESP_FAIL, which closes the connection.
bool aka_web_drain(httpd_req_t *req);
// Takes in a body that was asked for and does not matter. false if it is too
// long or did not arrive; the handler then returns ESP_FAIL.
bool aka_web_discard(httpd_req_t *req);
// Tells a client that waits before it sends the body to go on.
void aka_web_continue(httpd_req_t *req);
// Some of the body: how many bytes, or -1 when the sender has gone, is silent
// for too long, or the server stops.
int aka_web_recv(httpd_req_t *req, char *buffer, size_t len);
// The whole of a short body, with a 0 behind it. false if it is longer than
// `size` - 1 or did not arrive.
bool aka_web_body(httpd_req_t *req, char *buffer, size_t size);
// The length the sender announced. false for a body sent in pieces (no length),
// or one too long for any file on the card.
bool aka_web_length(httpd_req_t *req, uint32_t *bytes);

// Sends `len` bytes as they are, past the server's own framing.
bool aka_web_send_raw(httpd_req_t *req, const char *data, size_t len);

// False, and answered: a part of `path` is on the card under another spelling
// than this one (see aka_web_store_spelled).
bool aka_web_spelled(httpd_req_t *req, const char *path, esp_err_t *result);

// The card path after the first `prefix` characters of the request's address.
// false: answered with 400, 403 or 503; the handler returns `*result`.
bool aka_web_uri_path(httpd_req_t *req, size_t prefix, char path[AKA_WEB_PATH_MAX],
                      esp_err_t *result);
// The same for a path that a client wrote into a JSON body (not encoded).
bool aka_web_json_path(httpd_req_t *req, const char *rel, char path[AKA_WEB_PATH_MAX],
                       esp_err_t *result);
// false: no card, answered with 503.
bool aka_web_card(httpd_req_t *req, esp_err_t *result);
// Whether the file that is heard is `path` or lies in it: it then stays.
bool aka_web_playing(const char *path);
