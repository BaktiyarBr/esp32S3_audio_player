#pragma once

#include "lwip/dns.h"

static inline err_t tcpip_callback(void (*fn)(void *arg), void *arg)
{
    fn(arg);
    return ERR_OK;
}
