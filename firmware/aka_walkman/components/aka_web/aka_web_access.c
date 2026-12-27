#include "aka_web_access.h"

#include <string.h>
#include <strings.h>

#define DECODED_BYTES 160 // "user:password"
#define BASIC "Basic "
#define SCHEME "http://"

// The names a router or mDNS gives the player.
static const char *const NAMES[] = {"walkman",      "walkman.local",     "walkman.lan",
                                    "walkman.home", "walkman.home.arpa", "walkman.fritz.box"};

// The length of `authority` without ":80" and a closing dot; `port_ok` is false
// for a port that is not digits.
static size_t name_length(const char *authority)
{
    size_t len = strcspn(authority, ":");
    if (len > 0 && authority[len - 1] == '.') {
        len--;
    }
    return len;
}

static bool port_sound(const char *authority)
{
    const char *colon = strchr(authority, ':');
    if (colon == NULL) {
        return true;
    }
    const size_t digits = strspn(colon + 1, "0123456789");
    return digits > 0 && colon[1 + digits] == '\0';
}

static bool same_name(const char *authority, size_t len, const char *name)
{
    return strlen(name) == len && strncasecmp(authority, name, len) == 0;
}

bool aka_web_host_ok(const char *host, const char *const *addresses, int count)
{
    if (!port_sound(host)) {
        return false;
    }
    const size_t len = name_length(host);
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        if (same_name(host, len, NAMES[i])) {
            return true;
        }
    }
    for (int i = 0; i < count; i++) {
        if (same_name(host, len, addresses[i])) {
            return true;
        }
    }
    return false;
}

// "name" or "name:port" with the default port left out.
static size_t plain_length(const char *authority)
{
    const size_t len = strlen(authority);
    return len > 3 && strcmp(authority + len - 3, ":80") == 0 ? len - 3 : len;
}

bool aka_web_same_origin(const char *origin, const char *fetch_site, const char *host)
{
    if (fetch_site != NULL && strcmp(fetch_site, "same-origin") != 0
        && strcmp(fetch_site, "none") != 0) {
        return false;
    }
    if (origin == NULL) {
        return true;
    }
    if (host == NULL || strncasecmp(origin, SCHEME, strlen(SCHEME)) != 0) {
        return false; // "null", another scheme
    }
    const char *from = origin + strlen(SCHEME);
    const size_t len = plain_length(from);
    return len == plain_length(host) && strncasecmp(from, host, len) == 0;
}

static int sextet(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

// Text of a Base64 string; false for a NUL inside, another character or no room.
static bool base64_text(const char *in, char *out, size_t size)
{
    uint32_t bits = 0;
    int held = 0;
    size_t used = 0;
    for (; *in != '\0' && *in != '='; in++) {
        const int value = sextet(*in);
        if (value < 0) {
            return false;
        }
        bits = bits << 6 | (uint32_t)value;
        held += 6;
        if (held >= 8) {
            held -= 8;
            const char byte = (char)(bits >> held);
            if (byte == '\0' || used + 1 >= size) {
                return false;
            }
            out[used++] = byte;
        }
    }
    out[used] = '\0';
    return in[strspn(in, "= ")] == '\0';
}

bool aka_web_basic_password(const char *authorization, char *out, size_t size)
{
    if (authorization == NULL || strncasecmp(authorization, BASIC, strlen(BASIC)) != 0) {
        return false;
    }
    const char *coded = authorization + strlen(BASIC);
    coded += strspn(coded, " ");
    char text[DECODED_BYTES];
    bool good = base64_text(coded, text, sizeof(text));
    const char *colon = good ? strchr(text, ':') : NULL;
    good = colon != NULL && strlen(colon + 1) < size;
    if (good) {
        strcpy(out, colon + 1);
    }
    memset(text, 0, sizeof(text));
    return good;
}

// Takes as long whether the first or the last character differs.
static bool secret_equal(const char *given, const char *set)
{
    const size_t length = strlen(set);
    const size_t given_length = strlen(given);
    unsigned differ = (unsigned)(length ^ given_length);
    for (size_t i = 0; i <= AKA_WEB_PASSWORD_MAX; i++) {
        const char a = i < given_length ? given[i] : '\0';
        const char b = i < length ? set[i] : '\0';
        differ |= (unsigned char)(a ^ b);
    }
    return differ == 0;
}

static aka_web_access_t check_password(const aka_web_request_t *request, aka_web_guard_t *guard,
                                       uint32_t now_ms)
{
    if (guard->paused && now_ms - guard->paused_at_ms < AKA_WEB_PAUSE_MS) {
        return AKA_WEB_PAUSED;
    }
    guard->paused = false;
    char given[AKA_WEB_PASSWORD_MAX + 1];
    if (!aka_web_basic_password(request->authorization, given, sizeof(given))) {
        return AKA_WEB_ASK_PASSWORD; // nothing was tried
    }
    const bool right = secret_equal(given, request->password);
    memset(given, 0, sizeof(given));
    if (right) {
        guard->wrong = 0;
        return AKA_WEB_ALLOW;
    }
    if (++guard->wrong >= AKA_WEB_TRIES) {
        guard->wrong = 0;
        guard->paused = true;
        guard->paused_at_ms = now_ms;
    }
    return AKA_WEB_ASK_PASSWORD;
}

aka_web_access_t aka_web_access(const aka_web_request_t *request, aka_web_guard_t *guard,
                                uint32_t now_ms)
{
    // No Host header: not a browser, which always sends one.
    if (request->host != NULL
        && !aka_web_host_ok(request->host, request->addresses, request->address_count)) {
        return AKA_WEB_WRONG_HOST;
    }
    if (!request->write) {
        return AKA_WEB_ALLOW;
    }
    if (!aka_web_same_origin(request->origin, request->fetch_site, request->host)) {
        return AKA_WEB_CROSS_SITE;
    }
    if (request->password[0] == '\0') {
        return request->from_setup_ap ? AKA_WEB_ALLOW : AKA_WEB_NO_PASSWORD;
    }
    return check_password(request, guard, now_ms);
}
