// Host stand-in for the board's terminal writer.
#include <unistd.h>

#include "aka_console_priv.h"

void aka_console_write(const char *data, size_t size)
{
    while (size > 0) {
        ssize_t written = write(STDOUT_FILENO, data, size);
        if (written <= 0) {
            return;
        }
        data += written;
        size -= (size_t)written;
    }
}
