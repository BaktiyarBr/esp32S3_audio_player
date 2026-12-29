// The pages: from the assets partition, else as built into the program, so that
// an update of the program alone still has them.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_web_handlers.h"
#include "aka_web_http.h"
#include "esp_heap_caps.h"

#define ASSETS "/assets/web/"
#define FILE_MAX_BYTES (64 * 1024)

extern const char index_html[] asm("_binary_index_html_start");
extern const char app_js[] asm("_binary_app_js_start");
extern const char style_css[] asm("_binary_style_css_start");

typedef struct {
    const char *uri;
    const char *file;
    const char *type;
    const char *built_in;
} page_t;

#define HTML "index.html", "text/html; charset=utf-8", index_html

static const page_t PAGES[] = {
    {"/", HTML},
    {"/settings", HTML},
    {"/eq", HTML},
    {"/files", HTML},
    {"/update", HTML},
    {"/app.js", "app.js", "text/javascript; charset=utf-8", app_js},
    {"/style.css", "style.css", "text/css; charset=utf-8", style_css},
};

// The file of the assets partition in PSRAM, NULL if there is none.
static char *from_assets(const char *file, size_t *length)
{
    char path[48];
    struct stat info;
    snprintf(path, sizeof(path), ASSETS "%s", file);
    if (stat(path, &info) != 0 || info.st_size <= 0 || info.st_size > FILE_MAX_BYTES) {
        return NULL;
    }
    FILE *in = fopen(path, "r");
    if (in == NULL) {
        return NULL;
    }
    char *text = heap_caps_malloc((size_t)info.st_size, MALLOC_CAP_SPIRAM);
    if (text != NULL && fread(text, 1, (size_t)info.st_size, in) != (size_t)info.st_size) {
        heap_caps_free(text);
        text = NULL;
    }
    (void)fclose(in);
    *length = (size_t)info.st_size;
    return text;
}

esp_err_t aka_web_static_handle(httpd_req_t *req)
{
    const size_t len = strcspn(req->uri, "?");
    const page_t *page = NULL;
    for (size_t i = 0; i < sizeof(PAGES) / sizeof(PAGES[0]) && page == NULL; i++) {
        if (strlen(PAGES[i].uri) == len && strncmp(req->uri, PAGES[i].uri, len) == 0) {
            page = &PAGES[i];
        }
    }
    if (page == NULL) {
        return aka_web_error(req, "404 Not Found", "not found");
    }
    if (req->method != HTTP_GET) {
        return aka_web_error(req, "405 Method Not Allowed", "not supported");
    }
    size_t length = 0;
    char *loaded = from_assets(page->file, &length);
    aka_web_headers(req);
    esp_err_t err = httpd_resp_set_type(req, page->type);
    if (err == ESP_OK) {
        err = loaded != NULL ? httpd_resp_send(req, loaded, (ssize_t)length)
                             : httpd_resp_send(req, page->built_in, HTTPD_RESP_USE_STRLEN);
    }
    heap_caps_free(loaded);
    return err;
}
