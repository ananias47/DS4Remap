/* netinfo.c — the console's LAN address, for the start-up message and portal. */
#include "netinfo.h"
#include <sys/types.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <stdio.h>
#include <string.h>

int netinfo_ip(char *out, size_t n) {
    struct ifaddrs *list = NULL, *it;
    out[0] = 0;
    if (getifaddrs(&list) != 0) return -1;
    int best = 0;                                     /* prefer private LAN ranges */
    for (it = list; it; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) continue;
        const struct sockaddr_in *sin = (const struct sockaddr_in *)it->ifa_addr;
        uint32_t a = ntohl(sin->sin_addr.s_addr);
        if ((a >> 24) == 127 || a == 0) continue;     /* loopback / unset */
        if ((a >> 16) == 0xA9FE) continue;            /* 169.254 link-local */
        int score = ((a >> 24) == 192 && ((a >> 16) & 0xFF) == 168) || (a >> 24) == 10 ||
                    ((a >> 24) == 172 && ((a >> 16) & 0xF0) == 16) ? 2 : 1;
        if (score > best) {
            char buf[INET_ADDRSTRLEN];
            if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) { snprintf(out, n, "%s", buf); best = score; }
        }
    }
    freeifaddrs(list);
    return out[0] ? 0 : -1;
}
