#pragma once
#include <stddef.h>
/* The console's LAN IPv4 address ("192.168.1.50"); empty string if none yet.
 * Returns 0 when an address was found. */
int netinfo_ip(char *out, size_t n);
