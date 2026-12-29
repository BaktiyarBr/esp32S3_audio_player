// The socket of aka_mpd_conn.h, with BSD calls: lwIP on the board, the system's
// own in the host tests.
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "aka_mpd_conn.h"

#define MS_PER_SECOND 1000
#define US_PER_MS 1000
#define SEND_WAIT_MS 3000

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static int fd = -1; // the task's only

// Until the socket can be read or written. 1, 0 for not in time, -1.
static int wait_for(int socket_fd, bool writing, uint32_t timeout_ms)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(socket_fd, &set);
    struct timeval time = {.tv_sec = timeout_ms / MS_PER_SECOND,
                           .tv_usec = (timeout_ms % MS_PER_SECOND) * US_PER_MS};
    const int ready = select(socket_fd + 1, writing ? NULL : &set, writing ? &set : NULL, NULL,
                             &time);
    return ready > 0 ? 1 : ready;
}

// A socket connected to `address` within the time, or -1. Stays non-blocking.
static int open_to(const struct addrinfo *address, uint32_t timeout_ms)
{
    const int out = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (out < 0) {
        return -1;
    }
    const int flags = fcntl(out, F_GETFL, 0);
    bool open = flags >= 0 && fcntl(out, F_SETFL, flags | O_NONBLOCK) == 0;
    if (open && connect(out, address->ai_addr, address->ai_addrlen) != 0) {
        int failure = 0;
        socklen_t size = sizeof(failure);
        open = errno == EINPROGRESS && wait_for(out, true, timeout_ms) == 1
               && getsockopt(out, SOL_SOCKET, SO_ERROR, &failure, &size) == 0 && failure == 0;
    }
    if (!open) {
        close(out);
        return -1;
    }
    return out;
}

bool aka_mpd_port_connect(const char *host, uint16_t port, uint32_t timeout_ms)
{
    aka_mpd_port_close();
    char service[8];
    snprintf(service, sizeof(service), "%u", (unsigned)port);
    const struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM};
    struct addrinfo *found = NULL;
    if (getaddrinfo(host, service, &hints, &found) != 0) {
        return false;
    }
    for (const struct addrinfo *at = found; at != NULL && fd < 0; at = at->ai_next) {
        fd = open_to(at, timeout_ms);
    }
    freeaddrinfo(found);
    return fd >= 0;
}

int aka_mpd_port_recv(char *data, size_t size, uint32_t timeout_ms)
{
    if (fd < 0) {
        return -1;
    }
    const int ready = wait_for(fd, false, timeout_ms);
    if (ready <= 0) {
        return ready;
    }
    const int got = (int)recv(fd, data, size, 0);
    if (got > 0) {
        return got;
    }
    return got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
}

bool aka_mpd_port_send(const char *data, size_t length)
{
    size_t done = 0;
    while (fd >= 0 && done < length) {
        if (wait_for(fd, true, SEND_WAIT_MS) != 1) {
            return false;
        }
        const int sent = (int)send(fd, data + done, length - done, MSG_NOSIGNAL);
        if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            return false;
        }
        done += sent > 0 ? (size_t)sent : 0;
    }
    return fd >= 0;
}

void aka_mpd_port_close(void)
{
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}
