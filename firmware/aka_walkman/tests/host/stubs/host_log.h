// Captured log of the host tests, one "<level> <tag>: <message>" per line.
#pragma once

void aka_host_log(char level, const char *tag, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
const char *aka_host_log_text(void);
void aka_host_log_reset(void);
