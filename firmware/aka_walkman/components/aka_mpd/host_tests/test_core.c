// The MPD mode from connecting to sound: retries, idle, errors, the player's
// keys and other sources (ticket 044, FR-1 to FR-4).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_mpd_core.h"
#include "host_log.h"
#include "unity.h"

#define SENT_BYTES 8192
#define REPLY_BYTES 16384

static struct {
    uint32_t now;
    // the server
    bool down;        // refuses connections
    bool connected;
    bool idling;
    char state[8];
    int song;
    char title[64];
    int volume;
    char password[32];
    bool allowed;
    char ack_next[96]; // refuse the next command with this
    char sent[SENT_BYTES];
    char reply[REPLY_BYTES];
    size_t reply_at;
    int connects;
    // the settings
    char server[AKA_MPD_SERVER_BYTES];
    char url[AKA_STREAM_URL_MAX];
    char secret[AKA_MPD_PASSWORD_BYTES];
    // network
    bool wifi_wanted;
    bool wifi_up;
    // the stream
    int streams_open;
    int opens;
    aka_stream_info_t info;
    aka_stream_closed_fn closed; // of the source that is out
    void *closed_ctx;
    aka_src_t src;
    // the player
    bool busy;
    int plays;
    int stops;
    int resumes;
    // what is shown
    aka_session_info_t session;
    bool session_on;
    char toast[96];
    aka_mpd_view_t view;
    // pages
    uint32_t latest;
    uint32_t answered;
    bool answered_good;
    aka_mpd_page_t page;
} fake;

// ---------------- the fake server ----------------

__attribute__((format(printf, 1, 2))) static void say(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    const size_t used = strlen(fake.reply);
    vsnprintf(fake.reply + used, sizeof(fake.reply) - used, format, args);
    va_end(args);
}

static void reply_status(void)
{
    say("volume: %d\nplaylistlength: 3\nstate: %s\nsong: %d\nsongid: %d\n", fake.volume, fake.state,
        fake.song, fake.song + 10);
    say("elapsed: 5.000\nduration: 200.000\nOK\n");
}

static void answer(const char *line)
{
    if (strncmp(line, "password ", 9) == 0) {
        char wanted[48];
        snprintf(wanted, sizeof(wanted), "password \"%s\"", fake.password);
        fake.allowed = strcmp(line, wanted) == 0;
        say(fake.allowed ? "OK\n" : "ACK [3@0] {password} incorrect password\n");
        return;
    }
    if (fake.ack_next[0] != '\0' && strncmp(line, "status", 6) != 0) {
        say("ACK [50@0] {x} %s\n", fake.ack_next);
        fake.ack_next[0] = '\0';
        return;
    }
    if (fake.password[0] != '\0' && !fake.allowed) {
        say("ACK [4@0] {status} you don't have permission\n");
        return;
    }
    if (strcmp(line, "status") == 0) {
        reply_status();
    } else if (strcmp(line, "currentsong") == 0) {
        say("file: a/%d.mp3\nTitle: %s\nArtist: Band\nAlbum: Record\nOK\n", fake.song, fake.title);
    } else if (strcmp(line, "list artist") == 0) {
        for (int i = 0; i < 120; i++) {
            say("Artist: A%03d\n", i);
        }
        say("OK\n");
    } else {
        if (strncmp(line, "play", 4) == 0 || strcmp(line, "pause 0") == 0) {
            snprintf(fake.state, sizeof(fake.state), "play");
        } else if (strcmp(line, "pause 1") == 0) {
            snprintf(fake.state, sizeof(fake.state), "pause");
        } else if (strcmp(line, "stop") == 0) {
            snprintf(fake.state, sizeof(fake.state), "stop");
        } else if (strcmp(line, "next") == 0) {
            fake.song++;
        }
        say("OK\n");
    }
}

bool aka_mpd_port_connect(const char *host, uint16_t port, uint32_t timeout_ms)
{
    (void)host;
    (void)port;
    (void)timeout_ms;
    fake.connects++;
    if (fake.down) {
        return false;
    }
    fake.connected = true;
    fake.idling = false;
    fake.allowed = false;
    fake.reply[0] = '\0';
    fake.reply_at = 0;
    say("OK MPD 0.23.5\n");
    return true;
}

int aka_mpd_port_recv(char *data, size_t size, uint32_t timeout_ms)
{
    const size_t left = strlen(fake.reply + fake.reply_at);
    if (left == 0) {
        fake.now += timeout_ms; // nothing comes
        return fake.connected ? 0 : -1;
    }
    const size_t count = left < size ? left : size;
    memcpy(data, fake.reply + fake.reply_at, count);
    fake.reply_at += count;
    if (fake.reply[fake.reply_at] == '\0') {
        fake.reply[0] = '\0';
        fake.reply_at = 0;
    }
    return (int)count;
}

bool aka_mpd_port_send(const char *data, size_t length)
{
    if (!fake.connected) {
        return false;
    }
    char line[512];
    snprintf(line, sizeof(line), "%.*s", (int)length - 1, data);
    const size_t used = strlen(fake.sent);
    snprintf(fake.sent + used, sizeof(fake.sent) - used, "%s;", line);
    if (strncmp(line, "idle ", 5) == 0) {
        fake.idling = true;
    } else if (strcmp(line, "noidle") == 0) {
        fake.idling = false;
        say("OK\n");
    } else {
        answer(line);
    }
    return true;
}

void aka_mpd_port_close(void)
{
    fake.connected = false;
    fake.idling = false;
}

// Something changed on the server: the idle ends.
static void changed(const char *state)
{
    snprintf(fake.state, sizeof(fake.state), "%s", state);
    if (fake.idling) {
        fake.idling = false;
        say("changed: player\nOK\n");
    }
}

// ---------------- the fake stream ----------------

struct aka_stream {
    int unused;
};

esp_err_t aka_stream_open(const char *url, aka_stream_t **out)
{
    static struct aka_stream stream;
    (void)url;
    fake.streams_open++;
    fake.opens++;
    fake.info = (aka_stream_info_t){.hint = ""};
    *out = &stream;
    return ESP_OK;
}

void aka_stream_close(aka_stream_t *stream)
{
    fake.streams_open -= stream != NULL ? 1 : 0;
}

void aka_stream_info(aka_stream_t *stream, aka_stream_info_t *out)
{
    (void)stream;
    *out = fake.info;
}

esp_err_t aka_stream_source(aka_stream_t *stream, aka_stream_closed_fn closed, void *ctx,
                            aka_src_t **out)
{
    (void)stream;
    fake.closed = closed;
    fake.closed_ctx = ctx;
    *out = &fake.src;
    return ESP_OK;
}

const char *aka_stream_error_text(aka_stream_error_t error)
{
    return error == AKA_STREAM_ERR_CONNECT ? "connect failed" : "server error";
}

// ---------------- the fake port ----------------

uint32_t aka_mpd_port_now_ms(void)
{
    return fake.now;
}
bool aka_mpd_port_quitting(void)
{
    return false;
}
void *aka_mpd_port_alloc(size_t bytes)
{
    return malloc(bytes);
}
void aka_mpd_port_free(void *memory)
{
    free(memory);
}
void aka_mpd_port_wifi(bool wanted)
{
    fake.wifi_wanted = wanted;
}
bool aka_mpd_port_wifi_up(void)
{
    return fake.wifi_up;
}
void aka_mpd_port_busy(bool on)
{
    (void)on;
}
bool aka_mpd_port_player_busy(void)
{
    return fake.busy;
}

void aka_mpd_port_settings(char server[AKA_MPD_SERVER_BYTES], char stream[AKA_STREAM_URL_MAX],
                           char password[AKA_MPD_PASSWORD_BYTES])
{
    strcpy(server, fake.server);
    strcpy(stream, fake.url);
    strcpy(password, fake.secret);
}

static void close_source(bool ran_out)
{
    aka_stream_closed_fn closed = fake.closed;
    fake.closed = NULL;
    fake.busy = false;
    if (closed != NULL) {
        closed(fake.closed_ctx, ran_out);
    }
}

esp_err_t aka_mpd_port_play(aka_src_t *src, const char *hint, const aka_session_info_t *info)
{
    (void)src;
    (void)hint;
    (void)info;
    fake.plays++;
    fake.busy = true;
    return ESP_OK;
}

void aka_mpd_port_stop_player(void)
{
    fake.stops++;
    close_source(false);
}

void aka_mpd_port_resume_player(void)
{
    fake.resumes++;
}

void aka_mpd_port_session(const aka_session_info_t *info)
{
    fake.session = *info;
    fake.session_on = true;
}

void aka_mpd_port_session_end(void)
{
    fake.session_on = false;
}

void aka_mpd_port_toast(const char *text)
{
    snprintf(fake.toast, sizeof(fake.toast), "%s", text);
}

void aka_mpd_port_view(const aka_mpd_view_t *view)
{
    fake.view = *view;
}

void aka_mpd_port_page(uint32_t ticket, const aka_mpd_page_t *page)
{
    fake.answered = ticket;
    fake.answered_good = page != NULL;
    if (page != NULL) {
        fake.page = *page;
    }
}

uint32_t aka_mpd_port_latest_ticket(void)
{
    return fake.latest;
}

// ---------------- helpers ----------------

static void command(aka_mpd_op_t op, uint32_t value)
{
    aka_mpd_core_command(&(aka_mpd_cmd_t){.op = op, .value = value, .asked_ms = fake.now});
}

static void step_after(uint32_t ms)
{
    fake.now += ms;
    aka_mpd_core_step();
}

static void start(const char *state)
{
    snprintf(fake.state, sizeof(fake.state), "%s", state);
    TEST_ASSERT_TRUE(aka_mpd_core_begin());
    step_after(100);
}

// The stream has enough: the player gets it.
static void sound(void)
{
    step_after(100);
    fake.info = (aka_stream_info_t){.state = AKA_STREAM_READY, .hint = "mp3"};
    step_after(100);
    step_after(100);
}

static int sent_count(const char *line)
{
    int count = 0;
    for (const char *at = strstr(fake.sent, line); at != NULL; at = strstr(at + 1, line)) {
        count++;
    }
    return count;
}

static bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.now = 1000;
    fake.wifi_up = true;
    fake.volume = 100;
    snprintf(fake.title, sizeof(fake.title), "Song");
    snprintf(fake.server, sizeof(fake.server), "server");
    snprintf(fake.url, sizeof(fake.url), "http://server:8000/mpd.mp3");
    aka_host_log_reset();
}

void tearDown(void)
{
    aka_mpd_core_end();
    TEST_ASSERT_EQUAL(0, fake.streams_open);
    TEST_ASSERT_FALSE(fake.wifi_wanted);
    TEST_ASSERT_FALSE(fake.session_on);
}

// ---------------- the tests ----------------

static void test_connects_shows_the_song_and_idles(void)
{
    start("stop");
    TEST_ASSERT_TRUE(fake.wifi_wanted);
    TEST_ASSERT_TRUE(fake.view.connected);
    TEST_ASSERT_TRUE(fake.idling);
    TEST_ASSERT_TRUE(fake.session_on);
    TEST_ASSERT_EQUAL_STRING("Song", fake.session.title);
    TEST_ASSERT_EQUAL_STRING("Band", fake.session.artist);
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake.session.state);
    TEST_ASSERT_TRUE(logged("connected version=0.23.5"));
    TEST_ASSERT_TRUE(logged("state=stop"));
}

// A server that already plays is shown, not heard, until a user asks.
static void test_connecting_makes_no_sound(void)
{
    start("play");
    step_after(100);
    step_after(20000);
    TEST_ASSERT_EQUAL(0, fake.opens);
    TEST_ASSERT_EQUAL(0, fake.stops);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake.session.state);
    command(AKA_MPD_OP_TOGGLE, 0); // the play key: listen
    sound();
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_EQUAL(AKA_SESSION_PLAYING, fake.session.state);
    TEST_ASSERT_EQUAL(0, sent_count("pause 1;")); // the server was left alone
}

static void test_play_and_pause_start_and_stop_the_stream(void)
{
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    TEST_ASSERT_EQUAL(1, sent_count("play;"));
    TEST_ASSERT_EQUAL(1, fake.opens);
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_TRUE(logged("stream start"));
    command(AKA_MPD_OP_PAUSE, 0);
    step_after(100);
    TEST_ASSERT_EQUAL(0, fake.streams_open);
    TEST_ASSERT_FALSE(fake.busy);
    TEST_ASSERT_TRUE(logged("stream stop"));
    command(AKA_MPD_OP_TOGGLE, 0);
    sound();
    TEST_ASSERT_EQUAL(1, sent_count("pause 0;"));
    TEST_ASSERT_EQUAL(2, fake.plays);
}

// Another client presses play, pause and next.
static void test_another_client_drives_the_server(void)
{
    start("stop");
    snprintf(fake.title, sizeof(fake.title), "Second");
    fake.song = 1;
    changed("play");
    step_after(100);
    sound();
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_EQUAL_STRING("Second", fake.session.title);
    changed("pause");
    step_after(100);
    TEST_ASSERT_EQUAL(0, fake.streams_open);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake.session.state);
    changed("play");
    step_after(100);
    sound();
    TEST_ASSERT_EQUAL(2, fake.plays);
}

static void test_the_volume_of_the_server_is_never_touched(void)
{
    fake.volume = 100;
    start("play");
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    fake.volume = 5;
    changed("play");
    step_after(100);
    TEST_ASSERT_EQUAL(0, sent_count("setvol"));
}

static void test_the_elapsed_time_runs(void)
{
    start("play");
    step_after(3000);
    TEST_ASSERT_EQUAL(200000, fake.session.duration_ms);
    TEST_ASSERT_UINT32_WITHIN(400, 8000, fake.session.position_ms);
}

static void test_a_lost_server_is_tried_every_ten_seconds(void)
{
    start("play");
    command(AKA_MPD_OP_TOGGLE, 0);
    sound();
    fake.down = true;
    fake.connected = false;
    step_after(100);
    TEST_ASSERT_TRUE(logged("mpd: lost"));
    step_after(100);
    TEST_ASSERT_EQUAL(0, fake.streams_open);
    TEST_ASSERT_EQUAL_STRING("Reconnecting", fake.session.title);
    const int before = fake.connects;
    step_after(9000);
    TEST_ASSERT_EQUAL(before, fake.connects);
    step_after(1000);
    TEST_ASSERT_EQUAL(before + 1, fake.connects);
    TEST_ASSERT_TRUE(logged("mpd: reconnect"));
    step_after(10000);
    TEST_ASSERT_EQUAL(before + 2, fake.connects);
    aka_host_log_reset();
    fake.down = false;
    step_after(10000);
    TEST_ASSERT_TRUE(logged("mpd: connected"));
    sound();
    TEST_ASSERT_EQUAL(2, fake.plays); // the listening goes on
}

static void test_a_refused_command_is_reported(void)
{
    start("stop");
    snprintf(fake.ack_next, sizeof(fake.ack_next), "No such song");
    command(AKA_MPD_OP_PLAY_ID, 99);
    TEST_ASSERT_TRUE(logged("mpd: error No such song"));
    TEST_ASSERT_EQUAL_STRING("MPD: No such song", fake.toast);
    TEST_ASSERT_TRUE(fake.connected);
}

static void test_the_password_is_sent_and_never_logged(void)
{
    snprintf(fake.password, sizeof(fake.password), "hunter2");
    snprintf(fake.secret, sizeof(fake.secret), "hunter2");
    start("stop");
    TEST_ASSERT_TRUE(fake.view.connected);
    TEST_ASSERT_EQUAL(1, sent_count("password \"hunter2\";"));
    TEST_ASSERT_FALSE(logged("hunter2"));
}

static void test_a_wrong_password(void)
{
    snprintf(fake.password, sizeof(fake.password), "right");
    snprintf(fake.secret, sizeof(fake.secret), "wrong-one");
    start("stop");
    TEST_ASSERT_FALSE(fake.view.connected);
    TEST_ASSERT_TRUE(logged("error incorrect password"));
    TEST_ASSERT_FALSE(logged("wrong-one"));
}

static void test_no_server_set(void)
{
    fake.server[0] = '\0';
    start("stop");
    TEST_ASSERT_EQUAL(0, fake.connects);
    TEST_ASSERT_EQUAL_STRING("MPD: set mpd_server", fake.toast);
}

static void test_no_stream_set(void)
{
    fake.url[0] = '\0';
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    step_after(100);
    TEST_ASSERT_EQUAL(0, fake.opens);
    TEST_ASSERT_EQUAL_STRING("MPD: set mpd_stream", fake.toast);
    TEST_ASSERT_FALSE(fake.view.listening);
}

static void test_a_stream_that_keeps_failing_is_given_up(void)
{
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    for (int i = 0; i < 40; i++) {
        fake.info = (aka_stream_info_t){
            .state = AKA_STREAM_FAILED, .error = AKA_STREAM_ERR_CONNECT, .hint = ""};
        step_after(1000);
    }
    TEST_ASSERT_EQUAL(AKA_MPD_STREAM_TRIES, fake.opens);
    TEST_ASSERT_EQUAL_STRING("MPD: stream failed", fake.toast);
    TEST_ASSERT_FALSE(fake.view.listening);
}

static void test_an_underrun_fills_the_buffer_again(void)
{
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    fake.info.state = AKA_STREAM_WAITING;
    close_source(true);
    step_after(100);
    step_after(100);
    TEST_ASSERT_EQUAL_STRING("Buffering", fake.session.title);
    sound();
    TEST_ASSERT_EQUAL(2, fake.plays);
    TEST_ASSERT_EQUAL(1, fake.opens);
}

// A local file is played: the mode lets everything go until it is asked again.
static void test_another_source_takes_the_player(void)
{
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    const int stops = fake.stops;
    close_source(false);
    fake.busy = true; // the local player
    step_after(100);
    TEST_ASSERT_EQUAL(stops, fake.stops); // not ours to stop
    TEST_ASSERT_EQUAL(0, fake.streams_open);
    TEST_ASSERT_FALSE(fake.session_on);
    TEST_ASSERT_FALSE(fake.wifi_wanted);
    TEST_ASSERT_FALSE(fake.connected);
    TEST_ASSERT_FALSE(aka_mpd_core_awake());
    command(AKA_MPD_OP_PLAY, 0); // asked again
    step_after(100);
    TEST_ASSERT_TRUE(fake.wifi_wanted);
    TEST_ASSERT_TRUE(fake.session_on);
}

static void test_a_local_start_while_silent(void)
{
    start("stop");
    fake.busy = true;
    command(AKA_MPD_OP_PLAYER_STARTED, 0);
    TEST_ASSERT_FALSE(aka_mpd_core_awake());
}

// The decoder's failure is told by an event, which may come after the player
// has let the source go.
static void test_a_decode_error_told_late_is_still_shown(void)
{
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    close_source(false);
    step_after(100);
    step_after(100);
    command(AKA_MPD_OP_PLAYER_FAILED, 0);
    step_after(100);
    TEST_ASSERT_EQUAL_STRING("MPD: playback failed", fake.toast);
    TEST_ASSERT_EQUAL(0, fake.streams_open);
}

static void test_a_stop_of_the_player_ends_the_listening(void)
{
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    close_source(false);
    step_after(100);
    step_after(AKA_MPD_PLAYER_NEWS_MS);
    step_after(100);
    TEST_ASSERT_TRUE(logged("stopped: player"));
    TEST_ASSERT_EQUAL_STRING("", fake.toast);
    TEST_ASSERT_EQUAL(0, fake.streams_open);
    step_after(5000);
    TEST_ASSERT_EQUAL(1, fake.plays);
}

static void test_the_player_paused_by_someone_else(void)
{
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    command(AKA_MPD_OP_PLAYER_PAUSED, 0);
    step_after(100);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake.session.state);
    command(AKA_MPD_OP_TOGGLE, 0);
    TEST_ASSERT_EQUAL(1, fake.resumes);
    TEST_ASSERT_EQUAL(0, sent_count("pause 1;"));
}

static void test_queue_commands(void)
{
    start("stop");
    aka_mpd_query_t *query = malloc(sizeof(*query));
    *query = (aka_mpd_query_t){.kind = AKA_MPD_TRACKS};
    snprintf(query->artist, sizeof(query->artist), "Guns N' \"Roses\"");
    snprintf(query->album, sizeof(query->album), "Appetite");
    aka_mpd_core_command(&(aka_mpd_cmd_t){
        .op = AKA_MPD_OP_PLAY_ALBUM, .value = 1, .asked_ms = fake.now, .data = query});
    TEST_ASSERT_NOT_NULL(
        strstr(fake.sent,
               "clear;noidle;findadd artist \"Guns N' \\\"Roses\\\"\" album \"Appetite\";play 1;"
                   + strlen("clear;noidle;")));
    command(AKA_MPD_OP_SEEK, 61500);
    command(AKA_MPD_OP_NEXT, 0);
    command(AKA_MPD_OP_PREV, 0);
    command(AKA_MPD_OP_CLEAR, 0);
    TEST_ASSERT_EQUAL(1, sent_count("seekcur 61.500;"));
    TEST_ASSERT_EQUAL(1, sent_count("next;"));
    TEST_ASSERT_EQUAL(1, sent_count("previous;"));
    TEST_ASSERT_EQUAL(2, sent_count("clear;"));
}

static void browse(uint32_t ticket, unsigned offset)
{
    aka_mpd_query_t *query = malloc(sizeof(*query));
    *query = (aka_mpd_query_t){.kind = AKA_MPD_ARTISTS, .offset = offset};
    fake.latest = ticket;
    aka_mpd_core_command(&(aka_mpd_cmd_t){
        .op = AKA_MPD_OP_BROWSE, .value = ticket, .asked_ms = fake.now, .data = query});
}

static void test_artists_come_in_pages(void)
{
    start("stop");
    browse(1, 0);
    TEST_ASSERT_EQUAL(1, fake.answered);
    TEST_ASSERT_TRUE(fake.answered_good);
    TEST_ASSERT_EQUAL(AKA_MPD_PAGE, fake.page.count);
    TEST_ASSERT_EQUAL(120, fake.page.total);
    TEST_ASSERT_TRUE(fake.page.more);
    TEST_ASSERT_EQUAL_STRING("A000", fake.page.entries[0].name);
    browse(2, 100);
    TEST_ASSERT_EQUAL(20, fake.page.count);
    TEST_ASSERT_FALSE(fake.page.more);
    TEST_ASSERT_EQUAL_STRING("A100", fake.page.entries[0].name);
}

// `settings set` while connected takes effect at once.
static void test_a_changed_setting_is_taken_up(void)
{
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    command(AKA_MPD_OP_STREAM_CHANGED, 0);
    sound();
    TEST_ASSERT_EQUAL(2, fake.opens);
    const int connects = fake.connects;
    command(AKA_MPD_OP_SERVER_CHANGED, 0);
    step_after(100);
    TEST_ASSERT_EQUAL(connects + 1, fake.connects);
    TEST_ASSERT_TRUE(fake.view.connected);
}

// A server that wants a password which is not set: told once, not every 10 s.
static void test_a_missing_password_is_told_once(void)
{
    snprintf(fake.password, sizeof(fake.password), "needed");
    start("stop");
    TEST_ASSERT_FALSE(fake.view.connected);
    TEST_ASSERT_EQUAL_STRING("MPD: you don't have permission", fake.toast);
    fake.toast[0] = '\0';
    step_after(AKA_MPD_RETRY_MS);
    step_after(AKA_MPD_RETRY_MS);
    TEST_ASSERT_EQUAL(3, fake.connects);
    TEST_ASSERT_EQUAL_STRING("", fake.toast);
}

// After another source took the player, changing the queue or looking at the
// server leaves that source alone.
static void test_only_a_wish_to_hear_takes_the_player_back(void)
{
    start("stop");
    fake.busy = true;
    command(AKA_MPD_OP_PLAYER_STARTED, 0);
    TEST_ASSERT_FALSE(aka_mpd_core_awake());
    command(AKA_MPD_OP_CLEAR, 0);
    step_after(100);
    TEST_ASSERT_TRUE(fake.view.connected);
    TEST_ASSERT_FALSE(fake.session_on);
    changed("play"); // another client
    step_after(100);
    step_after(100);
    TEST_ASSERT_EQUAL(0, fake.opens);
    TEST_ASSERT_TRUE(fake.busy);
    command(AKA_MPD_OP_WAKE, 0); // nothing to do: it is awake
    TEST_ASSERT_FALSE(fake.session_on);
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    TEST_ASSERT_TRUE(fake.session_on);
    TEST_ASSERT_EQUAL(1, fake.plays);
}

static void test_choosing_a_song_ends_a_hold(void)
{
    start("stop");
    command(AKA_MPD_OP_PLAY, 0);
    sound();
    command(AKA_MPD_OP_PLAYER_PAUSED, 0);
    command(AKA_MPD_OP_NEXT, 0);
    sound();
    TEST_ASSERT_EQUAL(2, fake.opens);
    TEST_ASSERT_EQUAL(AKA_SESSION_PLAYING, fake.session.state);
}

static void test_a_browse_without_a_server_fails(void)
{
    fake.down = true;
    start("stop");
    browse(3, 0);
    step_after(AKA_MPD_BROWSE_WAIT_MS);
    TEST_ASSERT_EQUAL(3, fake.answered);
    TEST_ASSERT_FALSE(fake.answered_good);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_connects_shows_the_song_and_idles);
    RUN_TEST(test_connecting_makes_no_sound);
    RUN_TEST(test_play_and_pause_start_and_stop_the_stream);
    RUN_TEST(test_another_client_drives_the_server);
    RUN_TEST(test_the_volume_of_the_server_is_never_touched);
    RUN_TEST(test_the_elapsed_time_runs);
    RUN_TEST(test_a_lost_server_is_tried_every_ten_seconds);
    RUN_TEST(test_a_refused_command_is_reported);
    RUN_TEST(test_the_password_is_sent_and_never_logged);
    RUN_TEST(test_a_wrong_password);
    RUN_TEST(test_no_server_set);
    RUN_TEST(test_no_stream_set);
    RUN_TEST(test_a_stream_that_keeps_failing_is_given_up);
    RUN_TEST(test_an_underrun_fills_the_buffer_again);
    RUN_TEST(test_another_source_takes_the_player);
    RUN_TEST(test_a_local_start_while_silent);
    RUN_TEST(test_a_decode_error_told_late_is_still_shown);
    RUN_TEST(test_a_stop_of_the_player_ends_the_listening);
    RUN_TEST(test_the_player_paused_by_someone_else);
    RUN_TEST(test_queue_commands);
    RUN_TEST(test_artists_come_in_pages);
    RUN_TEST(test_a_changed_setting_is_taken_up);
    RUN_TEST(test_a_missing_password_is_told_once);
    RUN_TEST(test_only_a_wish_to_hear_takes_the_player_back);
    RUN_TEST(test_choosing_a_song_ends_a_hold);
    RUN_TEST(test_a_browse_without_a_server_fails);
    return UNITY_END();
}
