/* ifaddrs.h for Horizon: libnx's BSD stack has no interface list, and NIFM reports the console's one IPv4
 * address. net.c uses getifaddrs to pick the LAN address it advertises (ranked: 192.168/10/172.16 before
 * anything else). This reports that one address, as an address in the home-network class, so the ranking
 * picks it; there is no netmask to report. */
#ifndef ATIV_SWITCH_IFADDRS_H
#define ATIV_SWITCH_IFADDRS_H

#include <sys/socket.h>

struct ifaddrs {
	struct ifaddrs *ifa_next;
	char *ifa_name;
	unsigned int ifa_flags;
	struct sockaddr *ifa_addr;
	struct sockaddr *ifa_netmask;
	void *ifa_data;
};

int getifaddrs(struct ifaddrs **out);
void freeifaddrs(struct ifaddrs *list);

#endif
