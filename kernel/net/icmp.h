#ifndef XV6_NET_ICMP_H
#define XV6_NET_ICMP_H

// include after net.h, ether.h and ip.h.

// Called by ip_input() with the ICMP message of a datagram from src to dst
// that came in on iface. data is only valid during the call.
void icmp_input(struct ip_iface *iface, ip_addr_t src, ip_addr_t dst,
                uchar *data, int len);

// Send an echo request to dst and wait up to timeout ticks for the reply.
// Return the round-trip time in ticks, or -1 if no reply came.
int icmp_ping(ip_addr_t dst, int seq, int timeout);

#endif
