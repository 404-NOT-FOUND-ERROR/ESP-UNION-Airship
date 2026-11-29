// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#if defined(ESP_PLATFORM)
#include "lwip/sockets.h"
#elif defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#endif

/* IDF's dual-stack HTTP listener reports IPv4 destinations as ::ffff:a.b.c.d.
 * Compare network-order bytes, accepting only the current station IPv4. */
static inline bool remote_http_local_ipv4_matches(const struct sockaddr *local,
                                                  size_t length, uint32_t expected)
{
    if (!local || length < offsetof(struct sockaddr, sa_family) + sizeof(local->sa_family)) return false;
    if (local->sa_family == AF_INET) {
        return length >= sizeof(struct sockaddr_in) &&
            ((const struct sockaddr_in *)local)->sin_addr.s_addr == expected;
    }
    if (local->sa_family == AF_INET6 && length >= sizeof(struct sockaddr_in6)) {
        const unsigned char *address =
            (const unsigned char *)&((const struct sockaddr_in6 *)local)->sin6_addr;
        const unsigned char mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 255};
        return !memcmp(address, mapped, sizeof(mapped)) &&
            !memcmp(address + sizeof(mapped), &expected, sizeof(expected));
    }
    return false;
}
