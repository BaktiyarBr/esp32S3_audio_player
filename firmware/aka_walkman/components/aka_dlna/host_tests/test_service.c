// The renderer as a control point sees it, over loopback (ticket 040, FR-1 to
// FR-4, eval E-5). The clock is the test's; the player is a fake.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "aka_dlna_desc.h"
#include "aka_dlna_server.h"
#include "aka_dlna_service.h"
#include "unity.h"

#define UDN "uuid:616b6100-646c-4e61-8000-000000000001"
#define REPLY 24000

static struct {
    uint32_t now;
    int volume;
    uint32_t position;
    aka_dlna_job_t job;
    int jobs;
    int allocations;
} fake;

static aka_dlna_t *dlna;
static char reply[REPLY];

static void *take(size_t bytes)
{
    fake.allocations++;
    return malloc(bytes);
}

static void give(void *memory)
{
    fake.allocations -= memory != NULL ? 1 : 0;
    free(memory);
}

static uint32_t now_ms(void)
{
    return fake.now;
}
static uint32_t any_number(void)
{
    return 41;
}

static bool job(void *ctx, const aka_dlna_job_t *wanted)
{
    (void)ctx;
    fake.job = *wanted;
    fake.jobs++;
    return true;
}

static int volume(void *ctx)
{
    (void)ctx;
    return fake.volume;
}
static void set_volume(void *ctx, int percent)
{
    (void)ctx;
    fake.volume = percent;
}

static bool position(void *ctx, uint32_t *at, uint32_t *duration)
{
    (void)ctx;
    *at = fake.position;
    *duration = 0;
    return true;
}

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.volume = 30;
    const aka_dlna_config_t config = {.address = inet_addr("127.0.0.1"),
                                      .netmask = inet_addr("255.0.0.0"),
                                      .port = 0,
                                      .udn = UDN,
                                      .name = "aka_walkman",
                                      .alloc = take,
                                      .release = give,
                                      .now_ms = now_ms,
                                      .random = any_number};
    const aka_dlna_ports_t ports = {
        .job = job, .volume = volume, .set_volume = set_volume, .position = position};
    dlna = aka_dlna_open(&config, &ports);
    TEST_ASSERT_NOT_NULL(dlna);
}

void tearDown(void)
{
    aka_dlna_close(dlna);
    TEST_ASSERT_EQUAL(0, fake.allocations);
}

static void steps(int count)
{
    for (int i = 0; i < count; i++) {
        fake.now += 20;
        aka_dlna_step(dlna, 2);
    }
}

static int dial(void)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(aka_dlna_port(dlna))};
    to.sin_addr.s_addr = inet_addr("127.0.0.1");
    TEST_ASSERT_EQUAL(0, connect(fd, (struct sockaddr *)&to, sizeof(to)));
    return fd;
}

static void say(int fd, const char *text)
{
    TEST_ASSERT_EQUAL(strlen(text), send(fd, text, strlen(text), MSG_NOSIGNAL));
}

// The HTTP status of what has come, or 0 while nothing has. -1: closed.
static int heard(int fd)
{
    size_t len = 0;
    reply[0] = '\0';
    for (int i = 0; i < 40; i++) {
        steps(1);
        const ssize_t got = recv(fd, reply + len, REPLY - 1 - len, MSG_DONTWAIT);
        if (got == 0) {
            break;
        }
        len += got > 0 ? (size_t)got : 0;
        reply[len] = '\0';
    }
    if (len == 0) {
        return recv(fd, reply, 1, MSG_DONTWAIT) == 0 ? -1 : 0;
    }
    return atoi(reply + 9);
}

static const char *host(void)
{
    static char text[32];
    snprintf(text, sizeof(text), "127.0.0.1:%u", (unsigned)aka_dlna_port(dlna));
    return text;
}

static int ask(const char *method, const char *path, const char *headers)
{
    char request[1024];
    snprintf(request, sizeof(request), "%s %s HTTP/1.1\r\nHost: %s\r\n%s\r\n", method, path, host(),
             headers);
    const int fd = dial();
    say(fd, request);
    const int status = heard(fd);
    close(fd);
    return status;
}

// Sends an action; the connection stays for the reply.
static int post(aka_dlna_service_t service, const char *name, const char *args)
{
    static char request[4096];
    char body[2048];
    const int len = snprintf(body, sizeof(body),
                             "<s:Envelope><s:Body><u:%s><InstanceID>0</InstanceID>%s</u:%s>"
                             "</s:Body></s:Envelope>",
                             name, args, name);
    snprintf(request, sizeof(request),
             "POST %s HTTP/1.1\r\nHost: %s\r\nSOAPACTION: \"%s#%s\"\r\n"
             "Content-Length: %d\r\n\r\n%s",
             aka_dlna_control_path(service), host(), aka_dlna_service_type(service), name, len,
             body);
    const int fd = dial();
    say(fd, request);
    return fd;
}

static int call(aka_dlna_service_t service, const char *name, const char *args)
{
    const int fd = post(service, name, args);
    const int status = heard(fd);
    close(fd);
    return status;
}

#define SET_URI "<CurrentURI>http://127.0.0.1:1/x.flac</CurrentURI>"

static void test_the_descriptions_are_served(void)
{
    TEST_ASSERT_EQUAL(200, ask("GET", AKA_DLNA_DESC_PATH, ""));
    TEST_ASSERT_NOT_NULL(strstr(reply, "<friendlyName>aka_walkman</friendlyName>"));
    for (aka_dlna_service_t s = 0; s < AKA_DLNA_SERVICES; s++) {
        TEST_ASSERT_EQUAL(200, ask("GET", aka_dlna_scpd_path(s), ""));
        TEST_ASSERT_NOT_NULL(strstr(reply, "</scpd>"));
    }
    TEST_ASSERT_EQUAL(404, ask("GET", "/etc/passwd", ""));
}

static void test_a_request_under_another_name_is_refused(void)
{
    const int fd = dial();
    say(fd, "GET " AKA_DLNA_DESC_PATH " HTTP/1.1\r\nHost: evil.example:80\r\n\r\n");
    TEST_ASSERT_EQUAL(403, heard(fd));
    close(fd);
}

static void test_play_is_answered_when_the_player_has_opened(void)
{
    TEST_ASSERT_EQUAL(200, call(AKA_DLNA_AVT, "SetAVTransportURI", SET_URI));
    const int fd = post(AKA_DLNA_AVT, "Play", "<Speed>1</Speed>");
    TEST_ASSERT_EQUAL(0, heard(fd));
    TEST_ASSERT_EQUAL(AKA_DLNA_DO_OPEN, fake.job.act);
    TEST_ASSERT_EQUAL_STRING("http://127.0.0.1:1/x.flac", fake.job.uri);
    aka_dlna_opened(dlna, fake.job.play_id, 0, 60000);
    TEST_ASSERT_EQUAL(200, heard(fd));
    TEST_ASSERT_NOT_NULL(strstr(reply, "PlayResponse"));
    close(fd);
    TEST_ASSERT_EQUAL(AKA_DLNA_PLAYING, aka_dlna_state(dlna));
}

// Ticket 040, edge case: the address cannot be reached.
static void test_a_play_that_fails_says_so_and_stops(void)
{
    TEST_ASSERT_EQUAL(200, call(AKA_DLNA_AVT, "SetAVTransportURI", SET_URI));
    const int fd = post(AKA_DLNA_AVT, "Play", "");
    TEST_ASSERT_EQUAL(0, heard(fd));
    aka_dlna_opened(dlna, fake.job.play_id, AKA_DLNA_ERR_NOT_FOUND, 0);
    TEST_ASSERT_EQUAL(500, heard(fd));
    TEST_ASSERT_NOT_NULL(strstr(reply, "<errorCode>716</errorCode>"));
    close(fd);
    TEST_ASSERT_EQUAL(AKA_DLNA_STOPPED, aka_dlna_state(dlna));
}

static void test_a_stop_overtakes_a_play_that_waits(void)
{
    TEST_ASSERT_EQUAL(200, call(AKA_DLNA_AVT, "SetAVTransportURI", SET_URI));
    const int fd = post(AKA_DLNA_AVT, "Play", "");
    TEST_ASSERT_EQUAL(0, heard(fd));
    TEST_ASSERT_EQUAL(200, call(AKA_DLNA_AVT, "Stop", ""));
    TEST_ASSERT_EQUAL(AKA_DLNA_DO_STOP, fake.job.act);
    TEST_ASSERT_EQUAL(200, heard(fd));
    close(fd);
}

// A full volume from a control point reaches the player slowly.
static void test_volume_goes_up_gently(void)
{
    TEST_ASSERT_EQUAL(200, call(AKA_DLNA_AVT, "SetAVTransportURI", SET_URI));
    const int fd = post(AKA_DLNA_AVT, "Play", "");
    TEST_ASSERT_EQUAL(0, heard(fd));
    aka_dlna_opened(dlna, fake.job.play_id, 0, 600000);
    close(fd);
    TEST_ASSERT_EQUAL(200, call(AKA_DLNA_RC, "SetVolume",
                                "<Channel>Master</Channel><DesiredVolume>100</DesiredVolume>"));
    int before = fake.volume;
    TEST_ASSERT_EQUAL(30, before);
    for (int i = 0; i < 600; i++) {
        fake.position += 20;
        steps(1);
        TEST_ASSERT_TRUE(fake.volume - before <= 2);
        before = fake.volume;
    }
    TEST_ASSERT_EQUAL(100, fake.volume);
}

static int listener(uint16_t *port)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in any = {.sin_family = AF_INET};
    any.sin_addr.s_addr = inet_addr("127.0.0.1");
    socklen_t len = sizeof(any);
    TEST_ASSERT_EQUAL(0, bind(fd, (struct sockaddr *)&any, sizeof(any)));
    TEST_ASSERT_EQUAL(0, listen(fd, 4));
    TEST_ASSERT_EQUAL(0, getsockname(fd, (struct sockaddr *)&any, &len));
    *port = ntohs(any.sin_port);
    return fd;
}

// The next NOTIFY to the subscriber, acknowledged.
static void notified(int server)
{
    int fd = -1;
    for (int i = 0; i < 100 && fd < 0; i++) {
        steps(1);
        struct sockaddr_in from;
        socklen_t len = sizeof(from);
        fd_set set;
        FD_ZERO(&set);
        FD_SET(server, &set);
        struct timeval none = {0};
        if (select(server + 1, &set, NULL, NULL, &none) > 0) {
            fd = accept(server, (struct sockaddr *)&from, &len);
        }
    }
    TEST_ASSERT_TRUE(fd >= 0);
    size_t len = 0;
    for (int i = 0; i < 30; i++) {
        steps(1);
        const ssize_t got = recv(fd, reply + len, REPLY - 1 - len, MSG_DONTWAIT);
        len += got > 0 ? (size_t)got : 0;
    }
    reply[len] = '\0';
    say(fd, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
    steps(5);
    close(fd);
}

// Eval E-5.
static void test_a_subscriber_hears_of_a_change(void)
{
    uint16_t port = 0;
    const int server = listener(&port);
    char headers[128];
    snprintf(headers, sizeof(headers), "CALLBACK: <http://127.0.0.1:%u/cb>\r\nNT: upnp:event\r\n",
             (unsigned)port);
    TEST_ASSERT_EQUAL(200, ask("SUBSCRIBE", aka_dlna_event_path(AKA_DLNA_AVT), headers));
    TEST_ASSERT_NOT_NULL(strstr(reply, "SID: uuid:"));
    notified(server);
    TEST_ASSERT_NOT_NULL(strstr(reply, "NOTIFY /cb HTTP/1.1"));
    TEST_ASSERT_NOT_NULL(strstr(reply, "NO_MEDIA_PRESENT"));
    TEST_ASSERT_EQUAL(200, call(AKA_DLNA_AVT, "SetAVTransportURI", SET_URI));
    notified(server);
    TEST_ASSERT_NOT_NULL(strstr(reply, "<LastChange>"));
    TEST_ASSERT_NOT_NULL(strstr(reply, "TransportState val=&quot;STOPPED&quot;"));
    close(server);
}

static void test_silent_and_slow_peers_do_not_keep_others_out(void)
{
    int silent[AKA_DLNA_SERVER_CLIENTS + 2];
    for (size_t i = 0; i < sizeof(silent) / sizeof(silent[0]); i++) {
        silent[i] = dial();
        say(silent[i], "GET /");
        steps(2);
    }
    TEST_ASSERT_EQUAL(200, ask("GET", AKA_DLNA_DESC_PATH, ""));
    TEST_ASSERT_EQUAL(-1, heard(silent[0])); // gave its place
    fake.now += AKA_DLNA_REQUEST_MS;
    for (size_t i = 0; i < sizeof(silent) / sizeof(silent[0]); i++) {
        TEST_ASSERT_EQUAL(-1, heard(silent[i]));
        close(silent[i]);
    }
}

static void test_oversized_and_broken_requests(void)
{
    static char big[AKA_DLNA_HEAD_MAX + 100];
    memset(big, 'a', sizeof(big) - 1);
    int fd = dial();
    say(fd, big);
    TEST_ASSERT_EQUAL(431, heard(fd));
    close(fd);
    fd = dial();
    say(fd, "POST /dlna/ctl/avt HTTP/1.1\r\nContent-Length: 1000000\r\n\r\n");
    TEST_ASSERT_EQUAL(413, heard(fd));
    close(fd);
    fd = dial();
    say(fd, "rubbish\r\n\r\n");
    TEST_ASSERT_EQUAL(400, heard(fd));
    close(fd);
    TEST_ASSERT_EQUAL(500, call(AKA_DLNA_AVT, "SetAVTransportURI", "<CurrentURI>"));
    TEST_ASSERT_EQUAL(200, ask("GET", AKA_DLNA_DESC_PATH, ""));
}

static void test_a_new_network_keeps_the_media(void)
{
    TEST_ASSERT_EQUAL(200, call(AKA_DLNA_AVT, "SetAVTransportURI", SET_URI));
    TEST_ASSERT_TRUE(aka_dlna_network(dlna, inet_addr("127.0.0.1"), inet_addr("255.0.0.0")));
    TEST_ASSERT_EQUAL(AKA_DLNA_STOPPED, aka_dlna_state(dlna));
    TEST_ASSERT_EQUAL(200, ask("GET", AKA_DLNA_DESC_PATH, ""));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_descriptions_are_served);
    RUN_TEST(test_a_request_under_another_name_is_refused);
    RUN_TEST(test_play_is_answered_when_the_player_has_opened);
    RUN_TEST(test_a_play_that_fails_says_so_and_stops);
    RUN_TEST(test_a_stop_overtakes_a_play_that_waits);
    RUN_TEST(test_volume_goes_up_gently);
    RUN_TEST(test_a_subscriber_hears_of_a_change);
    RUN_TEST(test_silent_and_slow_peers_do_not_keep_others_out);
    RUN_TEST(test_oversized_and_broken_requests);
    RUN_TEST(test_a_new_network_keeps_the_media);
    return UNITY_END();
}
