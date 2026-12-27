// The client over a real socket (ticket 044, FR-1, FR-4, E-1): list, find,
// queue, status, ACK errors and quoting.
//
// The server is tools/fake_mpd.py, which this test starts. AKA_MPD_FAKE names
// one that runs already. AKA_TEST_MPD ("host" or "host:port") names a real MPD:
// then only reading is tested, unless AKA_TEST_MPD_CONTROL says that its queue
// may be changed and it holds the fake server's library. AKA_TEST_MPD_PASSWORD
// is its password.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "aka_mpd_list.h"
#include "unity.h"

#define ODD_ARTIST "Guns N' \"Roses\""
#define ODD_ALBUM "Use Your \"Illusion\" \\ I"

static aka_mpd_conn_t conn;
static aka_mpd_page_t page;
static aka_mpd_query_t query;
static char host[AKA_MPD_HOST_BYTES];
static uint16_t port;
static bool may_change; // the queue, and the library is the known one
static pid_t server_pid;

uint32_t aka_mpd_port_now_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

bool aka_mpd_port_quitting(void)
{
    return false;
}

// Starts the fake server and reads its port.
static void start_fake(void)
{
    char script[1024];
    snprintf(script, sizeof(script), "%s", __FILE__);
    for (int up = 0; up < 4; up++) { // host_tests, aka_mpd, components
        char *slash = strrchr(script, '/');
        if (slash != NULL) {
            *slash = '\0';
        }
    }
    strncat(script, "/tools/fake_mpd.py", sizeof(script) - strlen(script) - 1);
    int out[2];
    if (pipe(out) != 0) {
        exit(1);
    }
    server_pid = fork();
    if (server_pid == 0) {
        dup2(out[1], STDOUT_FILENO);
        close(out[0]);
        close(out[1]);
        execlp("python3", "python3", script, "--port", "0", "--print-port", (char *)NULL);
        _exit(127);
    }
    close(out[1]);
    char text[32] = "";
    if (read(out[0], text, sizeof(text) - 1) <= 0) {
        exit(1);
    }
    close(out[0]);
    snprintf(host, sizeof(host), "127.0.0.1");
    port = (uint16_t)atoi(text);
}

static void find_server(void)
{
    const char *real = getenv("AKA_TEST_MPD");
    const char *fake = getenv("AKA_MPD_FAKE");
    const char *given = real != NULL && real[0] != '\0' ? real : fake;
    may_change = given != real || getenv("AKA_TEST_MPD_CONTROL") != NULL;
    if (given == NULL || given[0] == '\0') {
        start_fake();
        may_change = true;
    } else if (!aka_mpd_address(given, host, &port)) {
        fprintf(stderr, "bad server address\n");
        exit(1);
    }
}

void setUp(void)
{
    const char *password = getenv("AKA_TEST_MPD_PASSWORD");
    TEST_ASSERT_EQUAL(AKA_MPD_OK,
                      aka_mpd_conn_open(&conn, host, port, password != NULL ? password : ""));
    query = (aka_mpd_query_t){.kind = AKA_MPD_ARTISTS};
}

void tearDown(void)
{
    aka_mpd_conn_close(&conn);
}

static void list(void)
{
    TEST_ASSERT_EQUAL_MESSAGE(AKA_MPD_OK, aka_mpd_list(&conn, &query, &page), conn.error);
}

static bool page_has(const char *name)
{
    for (unsigned i = 0; i < page.count; i++) {
        if (strcmp(page.entries[i].name, name) == 0) {
            return true;
        }
    }
    return false;
}

static aka_mpd_status_t status;

static void status_pair(void *ctx, const char *key, const char *value)
{
    (void)ctx;
    aka_mpd_status_field(&status, key, value);
}

static void run(const char *line)
{
    TEST_ASSERT_EQUAL_MESSAGE(AKA_MPD_OK, aka_mpd_conn_run(&conn, line, NULL, NULL), conn.error);
}

static void read_status(void)
{
    status = (aka_mpd_status_t){.song_pos = -1, .song_id = -1, .volume = -1};
    TEST_ASSERT_EQUAL(AKA_MPD_OK, aka_mpd_conn_run(&conn, "status\n", status_pair, NULL));
}

static void test_greeting_status_and_time(void)
{
    TEST_ASSERT_TRUE(conn.version[0] != '\0');
    const uint32_t since = aka_mpd_port_now_ms();
    list();
    TEST_ASSERT_LESS_THAN_UINT32(1000, aka_mpd_port_now_ms() - since);
    read_status();
}

static void test_an_error_is_told_and_the_connection_goes_on(void)
{
    TEST_ASSERT_EQUAL(AKA_MPD_ACK,
                      aka_mpd_conn_run(&conn, "nosuchcommand\n", NULL, NULL));
    TEST_ASSERT_TRUE(strstr(conn.error, "unknown command") != NULL);
    read_status();
}

static void test_search_with_quotes(void)
{
    query = (aka_mpd_query_t){.kind = AKA_MPD_SEARCH};
    snprintf(query.search, sizeof(query.search), "Guns N' \"Ro");
    list();
}

static void test_idle_and_noidle(void)
{
    TEST_ASSERT_EQUAL(AKA_MPD_OK, aka_mpd_conn_idle(&conn));
    TEST_ASSERT_FALSE(aka_mpd_conn_changed(&conn));
    read_status(); // ends the idle first
    TEST_ASSERT_FALSE(conn.idling);
}

static void test_artists_albums_and_tracks(void)
{
    if (!may_change) {
        TEST_IGNORE_MESSAGE("a real server: its library is not known");
    }
    list();
    TEST_ASSERT_EQUAL(AKA_MPD_PAGE, page.count);
    TEST_ASSERT_TRUE(page.more);
    TEST_ASSERT_GREATER_THAN_UINT(120, page.total);
    query.offset = (page.total - 1) / AKA_MPD_PAGE * AKA_MPD_PAGE;
    list();
    TEST_ASSERT_FALSE(page.more);
    TEST_ASSERT_GREATER_THAN_UINT(0, page.count);

    query = (aka_mpd_query_t){.kind = AKA_MPD_ALBUMS};
    snprintf(query.artist, sizeof(query.artist), "%s", ODD_ARTIST);
    list();
    TEST_ASSERT_EQUAL(2, page.count);
    TEST_ASSERT_TRUE(page_has(ODD_ALBUM));
    TEST_ASSERT_TRUE(page_has("Appetite"));

    query.kind = AKA_MPD_TRACKS;
    snprintf(query.album, sizeof(query.album), "%s", ODD_ALBUM);
    list();
    TEST_ASSERT_EQUAL(1, page.count);
    TEST_ASSERT_EQUAL_STRING("November Rain", page.entries[0].name);
    TEST_ASSERT_TRUE(page.entries[0].uri[0] != '\0');
}

static void test_tracks_in_pages(void)
{
    if (!may_change) {
        TEST_IGNORE_MESSAGE("a real server: its library is not known");
    }
    query = (aka_mpd_query_t){.kind = AKA_MPD_TRACKS};
    snprintf(query.artist, sizeof(query.artist), "Long Album");
    snprintf(query.album, sizeof(query.album), "Sixty");
    list();
    TEST_ASSERT_EQUAL(AKA_MPD_PAGE, page.count);
    TEST_ASSERT_TRUE(page.more);
    query.offset = AKA_MPD_PAGE;
    list();
    TEST_ASSERT_EQUAL(10, page.count);
    TEST_ASSERT_FALSE(page.more);
}

static void test_the_queue(void)
{
    if (!may_change) {
        TEST_IGNORE_MESSAGE("a real server: its queue is left alone");
    }
    query = (aka_mpd_query_t){.kind = AKA_MPD_TRACKS};
    snprintf(query.artist, sizeof(query.artist), "%s", ODD_ARTIST);
    snprintf(query.album, sizeof(query.album), "Appetite");
    char line[AKA_MPD_COMMAND_BYTES];
    TEST_ASSERT_TRUE(aka_mpd_findadd_command(&query, line, sizeof(line)));
    run("clear\n");
    run(line);
    read_status();
    TEST_ASSERT_EQUAL(2, status.queue_length);
    run("play 1\n");
    read_status();
    TEST_ASSERT_EQUAL(AKA_MPD_PLAYING, status.state);
    TEST_ASSERT_EQUAL(1, status.song_pos);
    run("previous\n");
    run("next\n");
    run("seekcur 1.500\n");
    run("pause 1\n");
    read_status();
    TEST_ASSERT_EQUAL(AKA_MPD_PAUSED, status.state);
    char id[32];
    snprintf(id, sizeof(id), "playid %d\n", status.song_id);
    run(id);
    run("stop\n");
    TEST_ASSERT_EQUAL(AKA_MPD_ACK, aka_mpd_conn_run(&conn, "playid 987654\n", NULL, NULL));
    run("clear\n");
}

int main(void)
{
    find_server();
    UNITY_BEGIN();
    RUN_TEST(test_greeting_status_and_time);
    RUN_TEST(test_an_error_is_told_and_the_connection_goes_on);
    RUN_TEST(test_search_with_quotes);
    RUN_TEST(test_idle_and_noidle);
    RUN_TEST(test_artists_albums_and_tracks);
    RUN_TEST(test_tracks_in_pages);
    RUN_TEST(test_the_queue);
    const int failed = UNITY_END();
    if (server_pid > 0) {
        kill(server_pid, SIGTERM);
        waitpid(server_pid, NULL, 0);
    }
    return failed;
}
