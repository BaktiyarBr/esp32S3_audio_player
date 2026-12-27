// The parts of the portal that need no board (aka_wifi_form.c,
// aka_wifi_dns.c).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_WIFI_HTML_BYTES 200 // a network's name with every character escaped

// The decoded value of `name` in an application/x-www-form-urlencoded body.
// false: not there, does not fit, or is not sound; `out` is then "".
bool aka_wifi_form_field(const char *body, const char *name, char *out, size_t size);
void aka_wifi_html_escape(const char *text, char *out, size_t size);
// One network of the list; returns its length, 0 if it does not fit.
size_t aka_wifi_page_choice(const char *ssid, char *out, size_t size);
// The reply to a DNS query, with `ip4` (network byte order) for every name.
// Returns its length, 0 for what is not answered.
size_t aka_wifi_dns_reply(const uint8_t *query, size_t length, uint32_t ip4, uint8_t *reply,
                          size_t size);
