// The receiver from login to sound against the stand-in access point, with a
// made-up web side and player. What a real account and Spotify's servers do
// cannot be settled here.
#include <stdio.h>
#include <string.h>

#include "aka_sp_core.h"
#include "host_log.h"
#include "sp_fake.h"
#include "sp_server.h"
#include "unity.h"

#define DEVICE_ID "0123456789012345678901234567890123456789"
#define STEP_MS 50

static struct {
    uint32_t now;
    // answers
    bool no_app_key;
    int token_status;
    aka_sp_play_result_t play_result;
    // seen
    char toast[96];
    unsigned toasts;
    unsigned plays;
    unsigned stops;
    unsigned saves;
    unsigned forgets;
    unsigned https;
    aka_sp_creds_t saved;
    aka_session_info_t info;
    bool shown;
    uint32_t play_from;
    // the player
    bool loaded;
    bool paused;
    uint32_t position;
    int volume;
    int loudest;
    int limit; // of a low battery; 0: none
    unsigned hushes;
    bool local;             // the player has a file of its own
    bool pick_during_fetch; // the user picks one while a track is being started
    bool fails_after_pick;  // and that start then fails
} fake;

static aka_sp_core_t *core;

static uint32_t port_now(void *ctx)
{
    (void)ctx;
    return fake.now;
}
static int64_t port_unix(void *ctx)
{
    (void)ctx;
    return 1700000000000 + fake.now;
}

static bool port_connect(void *ctx, const char *host, aka_sp_io_t *io)
{
    (void)ctx;
    TEST_ASSERT_EQUAL_STRING("ap-test.spotify.com:4070", host);
    sp_server_connect(io);
    return true;
}

static void port_disconnect(void *ctx)
{
    (void)ctx;
    sp_server_drop();
}

static bool answer(const char *json, int *status, uint8_t *out, size_t size, size_t *len)
{
    *status = 200;
    *len = strlen(json);
    TEST_ASSERT_LESS_OR_EQUAL(size, *len);
    memcpy(out, json, *len);
    return true;
}

static bool port_https(void *ctx, const aka_sp_https_t *request, int *status, uint8_t *out,
                       size_t size, size_t *len)
{
    (void)ctx;
    fake.https++;
    TEST_ASSERT_EQUAL_STRING_LEN("https://", request->url, 8);
    if (strstr(request->url, "apresolve") != NULL) {
        // Only hosts of spotify.com count.
        return answer("{\"accesspoint\":[\"evil.example:80\",\"spotify.com.evil:80\","
                      "\"ap-test.spotify.com:4070\"]}",
                      status, out, size, len);
    }
    if (strstr(request->url, "accounts.spotify.com/api/token") != NULL) {
        TEST_ASSERT_TRUE(request->post);
        TEST_ASSERT_NOT_NULL(strstr(request->body, "client_id=myid"));
        const bool ok = answer("{\"access_token\":\"tok\",\"expires_in\":3600}", status, out, size,
                               len);
        *status = fake.token_status;
        return ok;
    }
    if (strstr(request->url, "storage-resolve") != NULL) {
        TEST_ASSERT_EQUAL_STRING("tok", request->bearer);
        // The 320 kbit/s file.
        TEST_ASSERT_NOT_NULL(strstr(request->url, "/interactive/32010203"));
        return answer("{\"cdnurl\":[\"https://cdn.test/file\"]}", status, out, size, len);
    }
    TEST_ASSERT_NOT_NULL(strstr(request->url, "https://i.scdn.co/image/"));
    return answer("jpeg", status, out, size, len);
}

static aka_sp_play_result_t port_play(void *ctx, const char *url,
                                      const uint8_t key[AKA_SP_KEY_BYTES],
                                      const aka_session_info_t *info, uint32_t position_ms,
                                      aka_sp_may_start_fn may_start, void *arg)
{
    (void)ctx;
    (void)info;
    fake.plays++;
    TEST_ASSERT_EQUAL_STRING("https://cdn.test/file", url);
    TEST_ASSERT_EQUAL_UINT8(0x4b, key[0]);
    if (fake.fails_after_pick) {
        fake.fails_after_pick = false;
        fake.local = true;
        return AKA_SP_PLAY_FAILED;
    }
    if (fake.pick_during_fetch) {
        fake.pick_during_fetch = false;
        fake.local = true;
    }
    if (!may_start(arg)) {
        return AKA_SP_PLAY_TAKEN;
    }
    if (fake.play_result == AKA_SP_PLAY_OK) {
        fake.loaded = true;
        fake.paused = false;
        fake.position = position_ms;
        fake.play_from = position_ms;
    }
    return fake.play_result;
}

static void port_hush(void *ctx)
{
    (void)ctx;
    fake.hushes++;
    fake.local = false;
}
static bool port_local_file(void *ctx)
{
    (void)ctx;
    return fake.local;
}

static bool port_pause(void *ctx, bool pause)
{
    (void)ctx;
    fake.paused = pause;
    return fake.loaded;
}

static bool port_seek(void *ctx, uint32_t ms)
{
    (void)ctx;
    fake.position = ms;
    return fake.loaded;
}

static void port_stop(void *ctx)
{
    (void)ctx;
    fake.stops++;
    fake.loaded = false;
}
static uint32_t port_position(void *ctx)
{
    (void)ctx;
    return fake.position;
}

static void port_publish(void *ctx, const aka_session_info_t *info)
{
    (void)ctx;
    fake.shown = info != NULL;
    if (info != NULL) {
        fake.info = *info;
    }
}

static void port_toast(void *ctx, const char *text)
{
    (void)ctx;
    fake.toasts++;
    snprintf(fake.toast, sizeof(fake.toast), "%s", text);
}

static void port_save(void *ctx, const aka_sp_creds_t *creds)
{
    (void)ctx;
    if (creds == NULL) {
        fake.forgets++;
    } else {
        fake.saves++;
        fake.saved = *creds;
    }
}

static bool port_app_key(void *ctx, char *id, size_t id_size, char *secret, size_t secret_size)
{
    (void)ctx;
    snprintf(id, id_size, "myid");
    snprintf(secret, secret_size, "mysecret");
    return !fake.no_app_key;
}

static int port_volume(void *ctx)
{
    (void)ctx;
    return fake.volume;
}

static void port_set_volume(void *ctx, int level)
{
    (void)ctx;
    level = fake.limit > 0 && level > fake.limit ? fake.limit : level;
    fake.volume = level;
    fake.loudest = level > fake.loudest ? level : fake.loudest;
}

static bool port_cover(void *ctx, const uint8_t *jpeg, size_t len, uint8_t bits[AKA_SP_COVER_BYTES])
{
    (void)ctx;
    (void)jpeg;
    memset(bits, 0x55, AKA_SP_COVER_BYTES);
    return len > 0;
}

static const aka_sp_port_t PORT = {
    .now_ms = port_now,
    .unix_ms = port_unix,
    .connect = port_connect,
    .disconnect = port_disconnect,
    .https = port_https,
    .play = port_play,
    .hush = port_hush,
    .local_file = port_local_file,
    .pause = port_pause,
    .seek = port_seek,
    .stop = port_stop,
    .position_ms = port_position,
    .publish = port_publish,
    .toast = port_toast,
    .save = port_save,
    .app_key = port_app_key,
    .volume = port_volume,
    .set_volume = port_set_volume,
    .cover = port_cover,
};

static void run(unsigned steps)
{
    for (unsigned i = 0; i < steps; i++) {
        fake.now += STEP_MS;
        if (fake.loaded && !fake.paused) {
            fake.position += STEP_MS;
        }
        aka_sp_core_step(core, 0);
    }
}

static void log_in(void)
{
    aka_sp_creds_t creds = {
        .user = SP_SERVER_USER, .auth_type = 4, .auth = {1, 2, 3}, .auth_len = 3};
    aka_sp_core_login(core, &creds);
    run(5);
}

static void send(uint32_t type, unsigned tracks, uint32_t index, uint32_t position, uint32_t status)
{
    uint8_t frame[1024];
    sp_server_frame(frame, sp_fake_frame(frame, sizeof(frame), "the-app", type, DEVICE_ID, tracks,
                                         index, position, status));
    run(8);
}

static void load(unsigned tracks)
{
    send(AKA_SP_FRAME_LOAD, tracks, 0, 0, AKA_SP_STATUS_PLAY);
}

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.now = 1000;
    fake.token_status = 200;
    fake.volume = 30;
    fake.loudest = 30;
    sp_server_reset();
    aka_host_log_reset();
    core = aka_sp_core_new(&PORT, DEVICE_ID, "aka_walkman");
    TEST_ASSERT_NOT_NULL(core);
}

void tearDown(void)
{
    aka_sp_core_free(core);
    TEST_ASSERT_FALSE(sp_server.broken);
}

static void test_without_a_login_nothing_is_contacted(void)
{
    run(100);
    TEST_ASSERT_EQUAL(0, fake.https);
    TEST_ASSERT_EQUAL(0, sp_server.connects);
    TEST_ASSERT_EQUAL(AKA_SP_LOGGED_OUT, aka_sp_core_state(core));
}

static void test_login_keeps_the_reusable_credentials(void)
{
    log_in();
    TEST_ASSERT_EQUAL(AKA_SP_ONLINE, aka_sp_core_state(core));
    TEST_ASSERT_EQUAL(1, fake.saves);
    TEST_ASSERT_EQUAL_UINT32(1, fake.saved.auth_type);
    TEST_ASSERT_EQUAL(8, fake.saved.auth_len);
    TEST_ASSERT_EQUAL(1, sp_server.subscriptions);
    TEST_ASSERT_EQUAL(AKA_SP_FRAME_HELLO, sp_server.type);
    TEST_ASSERT_FALSE(sp_server.active);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "reusable"));
}

static void refused_login(int code, const char *toast)
{
    sp_server.login_error = code;
    log_in();
    run(400);
    TEST_ASSERT_EQUAL_STRING(toast, fake.toast);
    TEST_ASSERT_EQUAL(1, fake.forgets);
    TEST_ASSERT_EQUAL(0, fake.saves);
    TEST_ASSERT_EQUAL(1, sp_server.logins);
    TEST_ASSERT_EQUAL(AKA_SP_LOGGED_OUT, aka_sp_core_state(core));
}

static void test_an_account_without_premium_is_told(void)
{
    refused_login(AKA_SP_LOGIN_PREMIUM_REQUIRED, "spotify: premium required");
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "premium required"));
}

static void test_revoked_credentials_are_cleared(void)
{
    refused_login(AKA_SP_LOGIN_BAD_CREDENTIALS, "Spotify: log in again");
}

static void test_a_free_product_is_told(void)
{
    sp_server.product = "free";
    log_in();
    run(20);
    TEST_ASSERT_EQUAL_STRING("spotify: premium required", fake.toast);
    TEST_ASSERT_EQUAL(AKA_SP_LOGGED_OUT, aka_sp_core_state(core));
    TEST_ASSERT_EQUAL(1, fake.forgets);
}

static void test_a_load_ends_in_sound(void)
{
    sp_server.product = "premium";
    log_in();
    load(3);
    TEST_ASSERT_EQUAL(1, fake.hushes); // a file that played is stopped
    TEST_ASSERT_EQUAL(1, sp_server.meta_requests);
    TEST_ASSERT_EQUAL(1, sp_server.key_requests);
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_TRUE(fake.loaded);
    TEST_ASSERT_FALSE(fake.paused);
    TEST_ASSERT_TRUE(fake.shown);
    TEST_ASSERT_EQUAL_STRING("spotify", fake.info.source);
    TEST_ASSERT_EQUAL_STRING("A title", fake.info.title);
    TEST_ASSERT_EQUAL_STRING("An artist", fake.info.artist);
    TEST_ASSERT_EQUAL_STRING("An album", fake.info.album);
    TEST_ASSERT_EQUAL_STRING("Vorbis 320", fake.info.format);
    TEST_ASSERT_TRUE(fake.info.has_cover);
    TEST_ASSERT_EQUAL(AKA_SESSION_PLAYING, fake.info.state);
    TEST_ASSERT_EQUAL(AKA_SP_STATUS_PLAY, sp_server.status);
    TEST_ASSERT_TRUE(sp_server.active);
    TEST_ASSERT_TRUE(aka_sp_core_playing(core));
}

// The account is refused the key: one line, one message, and nothing is tried
// on its own.
static void test_a_refused_key_stops_cleanly(void)
{
    sp_server.key_error = 1;
    log_in();
    load(3);
    run(600);
    TEST_ASSERT_EQUAL_STRING("Spotify refused this account", fake.toast);
    TEST_ASSERT_EQUAL(1, fake.toasts);
    TEST_ASSERT_EQUAL(1, sp_server.key_requests);
    TEST_ASSERT_EQUAL(0, fake.plays);
    TEST_ASSERT_FALSE(fake.shown);
    TEST_ASSERT_EQUAL(AKA_SP_STATUS_STOP, sp_server.status);
    TEST_ASSERT_EQUAL(AKA_SP_ONLINE, aka_sp_core_state(core));
    TEST_ASSERT_EQUAL(0, fake.forgets);
    const char *line = strstr(aka_host_log_text(), "Spotify refused this account");
    TEST_ASSERT_NOT_NULL(line);
    TEST_ASSERT_NULL(strstr(line + 1, "Spotify refused this account"));
    // Asked again by the user: one more request, no more.
    send(AKA_SP_FRAME_PLAY, 0, 0, 0, 0);
    run(100);
    TEST_ASSERT_EQUAL(2, sp_server.key_requests);
}

static void test_a_key_that_does_not_open_the_file_is_a_refusal(void)
{
    fake.play_result = AKA_SP_PLAY_REFUSED;
    log_in();
    load(3);
    TEST_ASSERT_EQUAL_STRING("Spotify refused this account", fake.toast);
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_EQUAL(1, sp_server.key_requests);
    TEST_ASSERT_FALSE(fake.shown);
}

static void test_no_answer_to_the_key_request_ends_the_wait(void)
{
    sp_server.silent = true;
    log_in();
    load(1);
    run(250);
    TEST_ASSERT_EQUAL_STRING("Spotify: no answer", fake.toast);
    TEST_ASSERT_EQUAL(1, sp_server.key_requests);
}

static void test_without_an_app_key_it_says_what_is_missing(void)
{
    fake.no_app_key = true;
    log_in();
    load(1);
    TEST_ASSERT_EQUAL_STRING("Spotify: set spotify_id and spotify_secret", fake.toast);
    TEST_ASSERT_EQUAL(0, fake.plays);
}

static void test_a_refused_app_key_is_told(void)
{
    fake.token_status = 400;
    log_in();
    load(1);
    TEST_ASSERT_EQUAL_STRING("Spotify: app key refused", fake.toast);
    TEST_ASSERT_EQUAL(0, fake.plays);
}

static void test_tracks_that_are_not_available_are_passed_over_a_few_times(void)
{
    sp_server.track_forbidden = true;
    log_in();
    load(10);
    run(100);
    TEST_ASSERT_EQUAL(3, sp_server.meta_requests);
    TEST_ASSERT_EQUAL(0, sp_server.key_requests);
    TEST_ASSERT_EQUAL_STRING("Spotify: track not available", fake.toast);
}

static void test_the_controls_of_the_app(void)
{
    log_in();
    load(3);
    send(AKA_SP_FRAME_PAUSE, 0, 0, 0, 0);
    TEST_ASSERT_TRUE(fake.paused);
    TEST_ASSERT_EQUAL(AKA_SP_STATUS_PAUSE, sp_server.status);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake.info.state);
    send(AKA_SP_FRAME_PLAY, 0, 0, 0, 0);
    TEST_ASSERT_FALSE(fake.paused);
    uint8_t frame[256];
    size_t n = sp_fake_frame(frame, sizeof(frame), "the-app", AKA_SP_FRAME_SEEK, DEVICE_ID, 0, 0, 0,
                             0);
    frame[n++] = 13 << 3; // the seek position, 60000
    frame[n++] = 0xe0;
    frame[n++] = 0xd4;
    frame[n++] = 0x03;
    sp_server_frame(frame, n);
    run(2);
    TEST_ASSERT_UINT32_WITHIN(200, 60000, fake.position);
    send(AKA_SP_FRAME_NEXT, 0, 0, 0, 0);
    TEST_ASSERT_EQUAL(2, fake.plays);
    TEST_ASSERT_EQUAL(1, sp_server.key_requests); // the same file, so the same key
    // Within the first seconds: the track before.
    send(AKA_SP_FRAME_PREV, 0, 0, 0, 0);
    TEST_ASSERT_EQUAL(3, fake.plays);
    // Later: the same one from its start.
    run(100);
    send(AKA_SP_FRAME_PREV, 0, 0, 0, 0);
    TEST_ASSERT_EQUAL(3, fake.plays);
    TEST_ASSERT_LESS_THAN(1000, fake.position);
}

static void test_the_player_keys_and_the_end_of_a_track(void)
{
    log_in();
    load(2);
    aka_sp_core_event(core, AKA_SP_EVENT_PLAY_PAUSE, 0);
    TEST_ASSERT_TRUE(fake.paused);
    aka_sp_core_event(core, AKA_SP_EVENT_PLAY_PAUSE, 0);
    TEST_ASSERT_FALSE(fake.paused);
    fake.loaded = false; // it closed the source
    aka_sp_core_event(core, AKA_SP_EVENT_ENDED, 0);
    run(8);
    TEST_ASSERT_EQUAL(2, fake.plays);
    fake.loaded = false;
    aka_sp_core_event(core, AKA_SP_EVENT_ENDED, 0);
    run(8);
    TEST_ASSERT_EQUAL(2, fake.plays);
    TEST_ASSERT_FALSE(fake.shown);
    TEST_ASSERT_EQUAL(AKA_SP_STATUS_STOP, sp_server.status);
}

static void test_a_starved_track_is_loaded_again_a_few_times(void)
{
    log_in();
    load(1);
    for (int i = 0; i < 6; i++) {
        fake.loaded = false;
        aka_sp_core_event(core, AKA_SP_EVENT_STARVED, 0);
        run(8);
    }
    TEST_ASSERT_EQUAL(4, fake.plays);
    TEST_ASSERT_EQUAL(1, sp_server.key_requests); // the key is kept for the file
    TEST_ASSERT_EQUAL_STRING("Spotify: connection too slow", fake.toast);
}

static void test_bluetooth_stops_it(void)
{
    log_in();
    load(1);
    aka_sp_core_event(core, AKA_SP_EVENT_BLOCKED, 0);
    TEST_ASSERT_FALSE(fake.loaded);
    TEST_ASSERT_EQUAL_STRING("Spotify: turn Bluetooth off", fake.toast);
}

// Connecting changes no volume; quieter is at once; louder comes slowly and
// only with sound; leaving gives the user's level back.
static void test_the_app_cannot_make_it_suddenly_loud(void)
{
    log_in();
    TEST_ASSERT_EQUAL(30, fake.volume);
    TEST_ASSERT_EQUAL_UINT32(19661, sp_server.volume);
    uint8_t frame[256];
    size_t n = sp_fake_frame(frame, sizeof(frame), "the-app", AKA_SP_FRAME_VOLUME, DEVICE_ID, 0, 0,
                             0, 0);
    frame[n++] = 14 << 3; // full volume
    frame[n++] = 0xff;
    frame[n++] = 0xff;
    frame[n++] = 0x03;
    sp_server_frame(frame, n);
    run(200);
    TEST_ASSERT_EQUAL(30, fake.volume); // nothing plays
    TEST_ASSERT_EQUAL_UINT32(65535, sp_server.volume);
    load(1);
    TEST_ASSERT_LESS_OR_EQUAL(33, fake.volume);
    const int before = fake.volume;
    run(20); // one second
    TEST_ASSERT_INT_WITHIN(1, before + 10, fake.volume);
    send(AKA_SP_FRAME_PAUSE, 0, 0, 0, 0);
    run(12);
    const int held = fake.volume;
    run(100);
    TEST_ASSERT_EQUAL(held, fake.volume);
    n = sp_fake_frame(frame, sizeof(frame), "the-app", AKA_SP_FRAME_VOLUME, DEVICE_ID, 0, 0, 0, 0);
    frame[n++] = 14 << 3; // silent
    frame[n++] = 0;
    sp_server_frame(frame, n);
    run(2);
    TEST_ASSERT_EQUAL(0, fake.volume);
    TEST_ASSERT_EQUAL(30, aka_sp_core_user_volume(core));
    aka_sp_core_free(core);
    TEST_ASSERT_EQUAL(30, fake.volume);
    core = aka_sp_core_new(&PORT, DEVICE_ID, "aka_walkman");
}

static void test_another_device_takes_over(void)
{
    log_in();
    load(1);
    uint8_t frame[256];
    size_t n = sp_fake_frame(frame, sizeof(frame), "a-phone", AKA_SP_FRAME_NOTIFY, NULL, 0, 0, 0,
                             0);
    // Its device state: active since far in the future.
    static const uint8_t ACTIVE[] = {0x3a, 11,   0x50, 1,    0x78, 0x80, 0x80,
                                     0x80, 0x80, 0x80, 0x80, 0x80, 0x01};
    memcpy(frame + n, ACTIVE, sizeof(ACTIVE));
    sp_server_frame(frame, n + sizeof(ACTIVE));
    run(8);
    TEST_ASSERT_FALSE(fake.loaded);
    TEST_ASSERT_FALSE(fake.shown);
    TEST_ASSERT_FALSE(sp_server.active);
}

static void test_a_ping_is_answered_and_a_lost_connection_is_made_again(void)
{
    log_in();
    sp_server_ping(1700000000);
    run(2);
    TEST_ASSERT_EQUAL(1, sp_server.pongs);
    sp_server_drop();
    run(20);
    TEST_ASSERT_EQUAL(AKA_SP_CONNECTING, aka_sp_core_state(core));
    run(200);
    TEST_ASSERT_EQUAL(2, sp_server.connects);
    TEST_ASSERT_EQUAL(AKA_SP_ONLINE, aka_sp_core_state(core));
    aka_sp_core_network(core, false);
    run(400);
    TEST_ASSERT_EQUAL(2, sp_server.connects);
    aka_sp_core_network(core, true);
    run(10);
    TEST_ASSERT_EQUAL(3, sp_server.connects);
}

static void test_forget_logs_out(void)
{
    log_in();
    aka_sp_core_forget(core);
    TEST_ASSERT_EQUAL(AKA_SP_LOGGED_OUT, aka_sp_core_state(core));
    TEST_ASSERT_EQUAL(1, fake.forgets);
}

// The app asks for a volume, as the protocol's 0..65535.
static void app_volume(uint32_t wire)
{
    uint8_t frame[256];
    size_t n = sp_fake_frame(frame, sizeof(frame), "the-app", AKA_SP_FRAME_VOLUME, DEVICE_ID, 0, 0,
                             0, 0);
    frame[n++] = 14 << 3;
    for (; wire >= 0x80; wire >>= 7) {
        frame[n++] = (uint8_t)(wire | 0x80);
    }
    frame[n++] = (uint8_t)wire;
    sp_server_frame(frame, n);
    run(2);
}

static void test_a_load_cut_by_the_connection_is_made_again(void)
{
    sp_server.silent = true; // the key request stays open
    log_in();
    load(1);
    sp_server_drop();
    run(20);
    TEST_ASSERT_EQUAL(AKA_SP_CONNECTING, aka_sp_core_state(core));
    sp_server.silent = false;
    run(400);
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_TRUE(fake.loaded);
    TEST_ASSERT_FALSE(fake.paused);
}

static void test_a_track_handed_over_paused_makes_no_sound(void)
{
    log_in();
    send(AKA_SP_FRAME_LOAD, 1, 0, 0, AKA_SP_STATUS_PAUSE);
    TEST_ASSERT_EQUAL(0, fake.plays);
    TEST_ASSERT_TRUE(fake.shown);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake.info.state);
    TEST_ASSERT_EQUAL(AKA_SP_STATUS_PAUSE, sp_server.status);
    send(AKA_SP_FRAME_PLAY, 0, 0, 0, 0);
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_TRUE(fake.loaded);
}

static void test_a_refused_newcomer_leaves_the_stored_login(void)
{
    const aka_sp_creds_t owner = {.user = "the-owner", .auth_type = 1, .auth = {9}, .auth_len = 1};
    aka_sp_core_resume(core, &owner);
    // The server names another user in its welcome, one without Premium.
    sp_server.product = "free";
    run(20);
    TEST_ASSERT_EQUAL_STRING("spotify: premium required", fake.toast);
    TEST_ASSERT_EQUAL(0, fake.saves);
    TEST_ASSERT_EQUAL(0, fake.forgets);
}

static void test_another_premium_user_is_stored(void)
{
    const aka_sp_creds_t owner = {.user = "the-owner", .auth_type = 1, .auth = {9}, .auth_len = 1};
    aka_sp_core_resume(core, &owner);
    sp_server.product = "premium";
    run(20);
    TEST_ASSERT_EQUAL(1, fake.saves);
    TEST_ASSERT_EQUAL_STRING(SP_SERVER_USER, fake.saved.user);
}

static void test_a_volume_limit_is_not_taken_for_the_users_level(void)
{
    fake.limit = 80;
    log_in();
    load(1);
    app_volume(65535);
    run(1500);
    TEST_ASSERT_EQUAL(80, fake.volume);
    TEST_ASSERT_EQUAL(30, aka_sp_core_user_volume(core));
}

static void test_a_level_just_lowered_on_the_player_is_not_undone(void)
{
    log_in();
    load(1);
    app_volume(65535);
    run(400);
    TEST_ASSERT_GREATER_THAN(40, fake.volume);
    fake.volume = 10; // a key, not yet seen
    app_volume(32768);
    TEST_ASSERT_LESS_OR_EQUAL(11, fake.volume);
    TEST_ASSERT_EQUAL(10, aka_sp_core_user_volume(core));
}

static void test_a_local_file_takes_a_paused_track_over(void)
{
    log_in();
    send(AKA_SP_FRAME_LOAD, 1, 0, 0, AKA_SP_STATUS_PAUSE);
    aka_sp_core_event(core, AKA_SP_EVENT_LOCAL, 0);
    run(4);
    TEST_ASSERT_FALSE(fake.shown);
    TEST_ASSERT_FALSE(sp_server.active);
    TEST_ASSERT_EQUAL(0, fake.plays);
}

static void test_a_local_file_cancels_the_load_after_a_lost_connection(void)
{
    sp_server.silent = true;
    log_in();
    load(1);
    sp_server_drop();
    run(20);
    aka_sp_core_event(core, AKA_SP_EVENT_LOCAL, 0);
    sp_server.silent = false;
    run(400);
    TEST_ASSERT_EQUAL(AKA_SP_ONLINE, aka_sp_core_state(core));
    TEST_ASSERT_EQUAL(0, fake.plays);
    TEST_ASSERT_FALSE(fake.shown);
}

static void test_a_load_is_not_made_again_long_after(void)
{
    sp_server.silent = true;
    log_in();
    load(1);
    aka_sp_core_network(core, false);
    run(1300); // over a minute
    sp_server.silent = false;
    aka_sp_core_network(core, true);
    run(400);
    TEST_ASSERT_EQUAL(AKA_SP_ONLINE, aka_sp_core_state(core));
    TEST_ASSERT_EQUAL(0, fake.plays);
    // The user can still ask for it.
    send(AKA_SP_FRAME_PLAY, 0, 0, 0, 0);
    run(8);
    TEST_ASSERT_EQUAL(1, fake.plays);
}

static void test_a_limit_that_comes_while_loud_is_not_the_users_level(void)
{
    log_in();
    load(1);
    app_volume(65535);
    run(1500);
    TEST_ASSERT_GREATER_THAN(80, fake.volume);
    fake.limit = 80;
    fake.volume = 80; // set by the battery's task
    run(20);
    TEST_ASSERT_EQUAL(30, aka_sp_core_user_volume(core));
}

// The pick is made while the address, the cover and the first piece are fetched,
// when the session task hears of nothing.
static void test_a_file_picked_while_a_track_starts_wins(void)
{
    log_in();
    fake.pick_during_fetch = true;
    load(3);
    TEST_ASSERT_FALSE(fake.loaded);
    TEST_ASSERT_TRUE(fake.local);
    TEST_ASSERT_FALSE(fake.shown);
    TEST_ASSERT_FALSE(sp_server.active);
    // The app going on to the next track does not break into the user's file.
    send(AKA_SP_FRAME_NEXT, 0, 0, 0, 0);
    TEST_ASSERT_FALSE(fake.loaded);
    TEST_ASSERT_TRUE(fake.local);
}

// A file took over, then Play in the app: that file stops and the track plays.
static void test_play_in_the_app_takes_the_sound_back(void)
{
    log_in();
    load(3);
    fake.local = true; // picked while the track played
    fake.loaded = false;
    aka_sp_core_event(core, AKA_SP_EVENT_TAKEN, 0);
    send(AKA_SP_FRAME_PLAY, 0, 0, 0, 0);
    TEST_ASSERT_FALSE(fake.local);
    TEST_ASSERT_TRUE(fake.loaded);
}

static void test_a_file_picked_while_the_track_is_loaded_again_wins(void)
{
    log_in();
    load(3);
    fake.local = true;
    fake.loaded = false;
    aka_sp_core_event(core, AKA_SP_EVENT_TAKEN, 0);
    fake.pick_during_fetch = true; // another file, after Play in the app
    send(AKA_SP_FRAME_PLAY, 0, 0, 0, 0);
    TEST_ASSERT_TRUE(fake.local);
    TEST_ASSERT_FALSE(fake.loaded);
    TEST_ASSERT_FALSE(fake.shown);
}

// Also when the next track follows by itself.
static void test_a_file_picked_at_the_end_of_a_track_wins(void)
{
    log_in();
    load(3);
    fake.loaded = false;
    fake.local = true; // between the end and the next track's start
    aka_sp_core_event(core, AKA_SP_EVENT_ENDED, 0);
    run(8);
    TEST_ASSERT_TRUE(fake.local);
    TEST_ASSERT_FALSE(fake.loaded);
}

// Moved here paused while a file plays: that file goes on, and keeps the screens.
static void test_a_paused_hand_over_leaves_a_local_file_alone(void)
{
    log_in();
    fake.local = true;
    send(AKA_SP_FRAME_LOAD, 3, 0, 0, AKA_SP_STATUS_PAUSE);
    TEST_ASSERT_TRUE(fake.local);
    TEST_ASSERT_EQUAL(0, fake.hushes);
    TEST_ASSERT_FALSE(fake.shown);
    TEST_ASSERT_EQUAL(AKA_SP_STATUS_PAUSE, sp_server.status);
    send(AKA_SP_FRAME_PLAY, 0, 0, 0, 0);
    TEST_ASSERT_FALSE(fake.local);
    TEST_ASSERT_TRUE(fake.loaded);
}

// The keys of the screen and the app's frames pile up while a track starts.
static void test_a_play_from_before_the_pick_does_not_stop_the_file(void)
{
    log_in();
    fake.pick_during_fetch = true;
    uint8_t frame[1024];
    sp_server_frame(frame, sp_fake_frame(frame, sizeof(frame), "the-app", AKA_SP_FRAME_LOAD,
                                         DEVICE_ID, 3, 0, 0, AKA_SP_STATUS_PLAY));
    for (int i = 0; i < 8 && !fake.local; i++) {
        run(1);
    }
    TEST_ASSERT_TRUE(fake.local);
    aka_sp_core_event(core, AKA_SP_EVENT_PLAY_PAUSE, 0);
    sp_server_frame(frame, sp_fake_frame(frame, sizeof(frame), "the-app", AKA_SP_FRAME_PLAY,
                                         DEVICE_ID, 0, 0, 0, 0));
    run(1);
    TEST_ASSERT_TRUE(fake.local);
    TEST_ASSERT_FALSE(fake.loaded);
    // Given afterwards, it takes the sound.
    run(4);
    send(AKA_SP_FRAME_PLAY, 0, 0, 0, 0);
    TEST_ASSERT_FALSE(fake.local);
    TEST_ASSERT_TRUE(fake.loaded);
}

static void test_next_in_the_app_after_the_end_takes_the_sound(void)
{
    log_in();
    sp_server.track_forbidden = true; // ends with a message and nothing loaded
    load(10);
    run(100);
    TEST_ASSERT_EQUAL(AKA_SP_STATUS_STOP, sp_server.status);
    sp_server.track_forbidden = false;
    fake.local = true;
    send(AKA_SP_FRAME_NEXT, 0, 0, 0, 0);
    TEST_ASSERT_FALSE(fake.local);
    TEST_ASSERT_TRUE(fake.loaded);
}

static void test_a_queued_play_does_not_stop_a_file_picked_while_a_start_failed(void)
{
    log_in();
    fake.fails_after_pick = true;
    uint8_t frame[1024];
    sp_server_frame(frame, sp_fake_frame(frame, sizeof(frame), "the-app", AKA_SP_FRAME_LOAD,
                                         DEVICE_ID, 3, 0, 0, AKA_SP_STATUS_PLAY));
    for (int i = 0; i < 8 && !fake.local; i++) {
        run(1);
    }
    TEST_ASSERT_TRUE(fake.local);
    aka_sp_core_event(core, AKA_SP_EVENT_PLAY_PAUSE, 0);
    sp_server_frame(frame, sp_fake_frame(frame, sizeof(frame), "the-app", AKA_SP_FRAME_NEXT,
                                         DEVICE_ID, 0, 0, 0, 0));
    run(1);
    TEST_ASSERT_TRUE(fake.local);
    TEST_ASSERT_FALSE(fake.loaded);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_without_a_login_nothing_is_contacted);
    RUN_TEST(test_login_keeps_the_reusable_credentials);
    RUN_TEST(test_an_account_without_premium_is_told);
    RUN_TEST(test_revoked_credentials_are_cleared);
    RUN_TEST(test_a_free_product_is_told);
    RUN_TEST(test_a_load_ends_in_sound);
    RUN_TEST(test_a_refused_key_stops_cleanly);
    RUN_TEST(test_a_key_that_does_not_open_the_file_is_a_refusal);
    RUN_TEST(test_no_answer_to_the_key_request_ends_the_wait);
    RUN_TEST(test_without_an_app_key_it_says_what_is_missing);
    RUN_TEST(test_a_refused_app_key_is_told);
    RUN_TEST(test_tracks_that_are_not_available_are_passed_over_a_few_times);
    RUN_TEST(test_the_controls_of_the_app);
    RUN_TEST(test_the_player_keys_and_the_end_of_a_track);
    RUN_TEST(test_a_starved_track_is_loaded_again_a_few_times);
    RUN_TEST(test_bluetooth_stops_it);
    RUN_TEST(test_the_app_cannot_make_it_suddenly_loud);
    RUN_TEST(test_another_device_takes_over);
    RUN_TEST(test_a_ping_is_answered_and_a_lost_connection_is_made_again);
    RUN_TEST(test_forget_logs_out);
    RUN_TEST(test_a_paused_hand_over_leaves_a_local_file_alone);
    RUN_TEST(test_a_play_from_before_the_pick_does_not_stop_the_file);
    RUN_TEST(test_next_in_the_app_after_the_end_takes_the_sound);
    RUN_TEST(test_a_queued_play_does_not_stop_a_file_picked_while_a_start_failed);
    RUN_TEST(test_a_file_picked_while_a_track_starts_wins);
    RUN_TEST(test_play_in_the_app_takes_the_sound_back);
    RUN_TEST(test_a_file_picked_while_the_track_is_loaded_again_wins);
    RUN_TEST(test_a_file_picked_at_the_end_of_a_track_wins);
    RUN_TEST(test_a_local_file_takes_a_paused_track_over);
    RUN_TEST(test_a_local_file_cancels_the_load_after_a_lost_connection);
    RUN_TEST(test_a_load_is_not_made_again_long_after);
    RUN_TEST(test_a_limit_that_comes_while_loud_is_not_the_users_level);
    RUN_TEST(test_a_load_cut_by_the_connection_is_made_again);
    RUN_TEST(test_a_track_handed_over_paused_makes_no_sound);
    RUN_TEST(test_a_refused_newcomer_leaves_the_stored_login);
    RUN_TEST(test_another_premium_user_is_stored);
    RUN_TEST(test_a_volume_limit_is_not_taken_for_the_users_level);
    RUN_TEST(test_a_level_just_lowered_on_the_player_is_not_undone);
    return UNITY_END();
}
