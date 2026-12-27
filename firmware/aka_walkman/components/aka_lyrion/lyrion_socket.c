// Socket helpers with time limits.
#include "lyrion_socket.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

static struct timeval time_of(uint32_t ms)
{
    return (struct timeval){.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
}

bool lyrion_socket_wait(int fd, uint32_t wait_ms)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    struct timeval limit = time_of(wait_ms);
    return select(fd + 1, &set, NULL, NULL, &limit) > 0;
}

static bool finish_connect(int fd, uint32_t wait_ms)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    struct timeval limit = time_of(wait_ms);
    if (select(fd + 1, NULL, &set, NULL, &limit) <= 0) {
        return false;
    }
    int error = 0;
    socklen_t len = sizeof(error);
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && error == 0;
}

int lyrion_socket_connect(uint32_t ip4, uint16_t port, uint32_t wait_ms)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    const struct sockaddr_in address = {
        .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = ip4};
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    bool ok = connect(fd, (const struct sockaddr *)&address, sizeof(address)) == 0;
    ok = ok || (errno == EINPROGRESS && finish_connect(fd, wait_ms));
    fcntl(fd, F_SETFL, flags);
    const struct timeval limit = time_of(LYRION_SEND_WAIT_MS);
    ok = ok && setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit)) == 0;
    if (!ok) {
        close(fd);
        return -1;
    }
    return fd;
}

bool lyrion_socket_send(int fd, const void *data, size_t len)
{
    const char *p = data;
    while (len > 0) {
        const ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n <= 0) {
            return false;
        }
        p += n;
        len -= (size_t)n;
    }
    return true;
}
