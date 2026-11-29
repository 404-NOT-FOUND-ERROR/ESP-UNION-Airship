// SPDX-License-Identifier: Apache-2.0
#include "remote_http_address.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    const uint32_t station = htonl(0xc0a80102U), other = htonl(0xc0a80103U);
    struct sockaddr_in ipv4 = {.sin_family=AF_INET};
    ipv4.sin_addr.s_addr = station;
    assert(remote_http_local_ipv4_matches((struct sockaddr *)&ipv4, sizeof(ipv4), station));
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv4, sizeof(ipv4), other));
    puts("address: exact IPv4 station and wrong destination passed");
    assert(!remote_http_local_ipv4_matches(NULL, sizeof(ipv4), station));
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv4, 0, station));
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv4, sizeof(ipv4)-1, station));
    puts("address: null and truncated IPv4 passed");

    struct sockaddr_in6 ipv6 = {.sin6_family=AF_INET6};
    unsigned char *bytes = (unsigned char *)&ipv6.sin6_addr;
    bytes[10] = 255; bytes[11] = 255;
    memcpy(bytes+12, &station, sizeof(station));
    assert(remote_http_local_ipv4_matches((struct sockaddr *)&ipv6, sizeof(ipv6), station));
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv6, sizeof(ipv6), other));
    puts("address: exact mapped IPv6 station and wrong destination passed");
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv6, sizeof(ipv6)-1, station));
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv6, sizeof(ipv4), station));
    puts("address: truncated mapped IPv6 passed");
    bytes[0] = 0x20; bytes[1] = 0x01;
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv6, sizeof(ipv6), station));
    memset(bytes, 0, 16); bytes[15] = 1;
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv6, sizeof(ipv6), station));
    puts("address: native IPv6 and IPv6 loopback rejected passed");
    memcpy(bytes+12, &station, sizeof(station));
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv6, sizeof(ipv6), station));
    bytes[10] = 255;
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv6, sizeof(ipv6), station));
    puts("address: compatible and malformed mapped prefixes rejected passed");
    ipv4.sin_family = AF_UNSPEC;
    assert(!remote_http_local_ipv4_matches((struct sockaddr *)&ipv4, sizeof(ipv4), station));
    puts("address: unsupported address family rejected passed");
    puts("remote address: 7 dual-stack destination groups passed");
}
