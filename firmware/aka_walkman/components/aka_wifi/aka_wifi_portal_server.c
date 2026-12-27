// The captive portal on the board: the web page and the name server that run
// while the access point is up. The request body holds a password and is never
// logged.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_wifi_board.h"
#include "aka_wifi_portal.h"
#include "aka_wifi_priv.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#define TAG AKA_WIFI_TAG
#define PAGE_PATH "/assets/aka_wifi/portal.html"
#define PAGE_MARKER "<!--networks-->"
#define PAGE_MAX_BYTES 8192
#define BODY_MAX_BYTES 512
#define CHOICE_BYTES 512
#define URI_BYTES 32
#define SERVER_STACK_BYTES 6144
#define SERVER_SOCKETS 4
#define DNS_STACK_BYTES 3072
#define DNS_PACKET_BYTES 512
#define DNS_PORT 53
#define DNS_POLL_US (200 * 1000)
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

// The page as built into the program, for a player whose assets are older.
extern const char builtin_page[] asm("_binary_portal_html_start");

static httpd_handle_t server;
static TaskHandle_t dns_task;
static SemaphoreHandle_t dns_done;
static volatile bool dns_stop;
static uint32_t ap_ip4;
static char portal_uri[URI_BYTES]; // the DHCP server keeps the pointer

// ---------------- web page ----------------

// The page from the assets partition, NULL if there is none. To be freed.
static char *read_page(void)
{
    struct stat info;
    if (stat(PAGE_PATH, &info) != 0 || info.st_size <= 0 || info.st_size >= PAGE_MAX_BYTES) {
        return NULL;
    }
    FILE *file = fopen(PAGE_PATH, "r");
    if (file == NULL) {
        return NULL;
    }
    char *page = heap_caps_malloc(PAGE_MAX_BYTES, PSRAM_CAPS);
    if (page != NULL) {
        const size_t length = fread(page, 1, PAGE_MAX_BYTES - 1, file);
        page[length] = '\0';
    }
    fclose(file);
    return page;
}

// One entry per name; hidden networks are typed in.
static esp_err_t send_choices(httpd_req_t *req)
{
    static aka_wifi_seen_t seen[AKA_WIFI_SEEN_MAX]; // the server has one task
    static char choice[CHOICE_BYTES];
    const int count = aka_wifi_port_seen(seen, AKA_WIFI_SEEN_MAX);
    esp_err_t err = ESP_OK;
    for (int i = 0; i < count && err == ESP_OK; i++) {
        bool again = seen[i].ssid[0] == '\0';
        for (int j = 0; j < i && !again; j++) {
            again = strcmp(seen[i].ssid, seen[j].ssid) == 0;
        }
        if (!again && aka_wifi_page_choice(seen[i].ssid, choice, sizeof(choice)) > 0) {
            err = httpd_resp_sendstr_chunk(req, choice);
        }
    }
    return err;
}

static esp_err_t send_page(httpd_req_t *req)
{
    char *loaded = read_page();
    const char *page = loaded != NULL ? loaded : builtin_page;
    const char *marker = strstr(page, PAGE_MARKER);
    esp_err_t err = httpd_resp_set_type(req, "text/html; charset=utf-8");
    if (err == ESP_OK && marker == NULL) {
        err = httpd_resp_send(req, page, HTTPD_RESP_USE_STRLEN);
    } else if (err == ESP_OK) {
        err = httpd_resp_send_chunk(req, page, marker - page);
        err = err == ESP_OK ? send_choices(req) : err;
        err = err == ESP_OK
                  ? httpd_resp_sendstr_chunk(req, marker + strlen(PAGE_MARKER))
                  : err;
        err = err == ESP_OK ? httpd_resp_sendstr_chunk(req, NULL) : err;
    }
    heap_caps_free(loaded);
    return err;
}

static esp_err_t answer(httpd_req_t *req, const char *text)
{
    static char page[CHOICE_BYTES];
    snprintf(page, sizeof(page),
             "<!DOCTYPE html><meta charset=\"utf-8\"><meta name=\"viewport\" "
             "content=\"width=device-width\"><p>%s</p><p><a href=\"/\">Back</a></p>",
             text);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req, page);
}

static bool receive(httpd_req_t *req, char *body, size_t size)
{
    if (req->content_len == 0 || req->content_len >= size) {
        return false;
    }
    size_t have = 0;
    while (have < req->content_len) {
        const int got = httpd_req_recv(req, body + have, req->content_len - have);
        if (got <= 0) {
            return false;
        }
        have += (size_t)got;
    }
    body[have] = '\0';
    return true;
}

static esp_err_t save(httpd_req_t *req)
{
    static char body[BODY_MAX_BYTES]; // the server has one task
    aka_wifi_msg_t msg = {.type = AKA_WIFI_MSG_CHOSEN};
    const char *wrong = "bad request";
    if (receive(req, body, sizeof(body))) {
        // A typed name wins over a ticked one.
        const bool typed = aka_wifi_form_field(body, "other", msg.text, sizeof(msg.text))
                           && msg.text[0] != '\0';
        if (!typed) {
            (void)aka_wifi_form_field(body, "ssid", msg.text, sizeof(msg.text));
        }
        // A password that does not fit is rejected, not cut.
        const bool sound = aka_wifi_form_field(body, "pass", msg.pass, sizeof(msg.pass))
                           || strstr(body, "pass=") == NULL;
        wrong = sound ? aka_wifi_network_invalid(msg.text, msg.pass) : "password too long";
    }
    memset(body, 0, sizeof(body));
    if (wrong != NULL) {
        return answer(req, wrong);
    }
    // Before the join: it can move the access point to another channel.
    const esp_err_t err = answer(req,
                                 "The player is connecting. Its display shows the setup "
                                 "screen until that has worked.");
    if (aka_wifi_send(&msg) != ESP_OK) {
        ESP_LOGE(TAG, "portal: choice lost");
    }
    memset(&msg, 0, sizeof(msg));
    return err;
}

// Whatever a phone asks for to find out whether it is online leads here.
static esp_err_t redirect(httpd_req_t *req, httpd_err_code_t code)
{
    (void)code;
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", portal_uri);
    return httpd_resp_sendstr(req, "Open the player's setup page.");
}

static esp_err_t server_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = SERVER_STACK_BYTES;
    config.task_caps = PSRAM_CAPS;
    config.core_id = TASK_CORE;
    config.task_priority = TASK_PRIORITY;
    config.max_open_sockets = SERVER_SOCKETS;
    config.lru_purge_enable = true;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        server = NULL;
        return err;
    }
    const httpd_uri_t root = {.uri = "/", .method = HTTP_GET, .handler = send_page};
    const httpd_uri_t choose = {.uri = "/save", .method = HTTP_POST, .handler = save};
    err = httpd_register_uri_handler(server, &root);
    err = err == ESP_OK ? httpd_register_uri_handler(server, &choose) : err;
    return err == ESP_OK
               ? httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, redirect)
               : err;
}

// ---------------- name server ----------------

static void serve_names(int sock)
{
    static uint8_t query[DNS_PACKET_BYTES];
    static uint8_t reply[DNS_PACKET_BYTES];
    while (!dns_stop) {
        struct sockaddr_in from;
        socklen_t from_length = sizeof(from);
        const int length = recvfrom(sock, query, sizeof(query), 0, (struct sockaddr *)&from,
                                    &from_length);
        if (length <= 0) {
            continue; // the receive timeout, to look at dns_stop
        }
        const size_t size =
            aka_wifi_dns_reply(query, (size_t)length, ap_ip4, reply, sizeof(reply));
        if (size > 0
            && sendto(sock, reply, size, 0, (struct sockaddr *)&from, from_length) < 0) {
            ESP_LOGD(TAG, "dns send failed");
        }
    }
}

static void dns_main(void *arg)
{
    const int sock = (int)(intptr_t)arg;
    serve_names(sock);
    close(sock);
    xSemaphoreGive(dns_done);
    vTaskSuspend(NULL); // deleted by dns_end(), which frees the PSRAM stack
}

static esp_err_t dns_start(void)
{
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        return ESP_FAIL;
    }
    const struct sockaddr_in here = {.sin_family = AF_INET,
                                     .sin_port = htons(DNS_PORT),
                                     .sin_addr.s_addr = ap_ip4};
    const struct timeval poll = {.tv_usec = DNS_POLL_US};
    if (bind(sock, (const struct sockaddr *)&here, sizeof(here)) != 0
        || setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &poll, sizeof(poll)) != 0) {
        close(sock);
        return ESP_FAIL;
    }
    dns_stop = false;
    if (dns_done == NULL) {
        dns_done = xSemaphoreCreateBinary(); // kept for the next time
    }
    if (dns_done == NULL) {
        close(sock);
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCoreWithCaps(dns_main, "aka_dns", DNS_STACK_BYTES,
                                        (void *)(intptr_t)sock, TASK_PRIORITY, &dns_task,
                                        TASK_CORE, PSRAM_CAPS)
        != pdPASS) {
        dns_task = NULL;
        close(sock);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static void dns_end(void)
{
    if (dns_task == NULL) {
        return;
    }
    dns_stop = true;
    xSemaphoreTake(dns_done, portMAX_DELAY); // within one receive timeout
    vTaskDeleteWithCaps(dns_task);
    dns_task = NULL;
}

// ---------------- both ----------------

// Tells a phone with the DHCP answer that there is a portal (RFC 8910).
static void announce(esp_netif_t *ap)
{
    esp_err_t err = esp_netif_dhcps_stop(ap);
    if (err == ESP_OK || err == ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        err = esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI,
                                     portal_uri, strlen(portal_uri));
        const esp_err_t started = esp_netif_dhcps_start(ap);
        err = err == ESP_OK ? started : err;
    }
    if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
        ESP_LOGW(TAG, "portal not announced rc=%s", esp_err_to_name(err));
    }
}

esp_err_t aka_wifi_portal_start(esp_netif_t *ap)
{
    esp_netif_ip_info_t ip;
    esp_err_t err = esp_netif_get_ip_info(ap, &ip);
    if (err != ESP_OK) {
        return err;
    }
    ap_ip4 = ip.ip.addr;
    char text[URI_BYTES];
    aka_wifi_ip_text(ap_ip4, text, sizeof(text));
    snprintf(portal_uri, sizeof(portal_uri), "http://%.15s/", text);
    announce(ap);
    // Phones ask for many things that are not there.
    esp_log_level_set("httpd_uri", ESP_LOG_ERROR);
    esp_log_level_set("httpd_txrx", ESP_LOG_ERROR);
    esp_log_level_set("httpd_parse", ESP_LOG_ERROR);
    err = server_start();
    return err == ESP_OK ? dns_start() : err;
}

void aka_wifi_portal_stop(void)
{
    dns_end();
    if (server != NULL) {
        const esp_err_t err = httpd_stop(server);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "portal stop rc=%s", esp_err_to_name(err));
        }
        server = NULL;
    }
}
