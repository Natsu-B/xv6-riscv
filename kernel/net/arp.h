#ifndef XV6_NET_ARP_H
#define XV6_NET_ARP_H

#include "ip.h"

// Called by ether_input() with the payload of an ARP frame from dev.
void arp_input(struct netdev *dev, uchar *data, int len);

// Find the MAC of pa, an address on iface's network, and copy it to ha.
// Return -1 if it is not known yet; a request is sent, so the caller
// can try again once the reply is in.
int arp_resolve(struct ip_iface *iface, ip_addr_t pa, uchar *ha);

#endif
