#ifndef XV6_NET_ICMP_H
#define XV6_NET_ICMP_H

#include "ip.h"

#define ICMP_TYPE_ECHOREPLY    0
#define ICMP_TYPE_DEST_UNREACH 3
#define ICMP_TYPE_ECHO         8

// codes of ICMP_TYPE_DEST_UNREACH.
#define ICMP_CODE_NET_UNREACH     0
#define ICMP_CODE_HOST_UNREACH    1
#define ICMP_CODE_PROTO_UNREACH   2
#define ICMP_CODE_PORT_UNREACH    3
#define ICMP_CODE_FRAGMENT_NEEDED 4 // DF set, but the datagram is too large

// Called by ip_input() with the ICMP message of a datagram from src to dst
// that came in on iface. data is only valid during the call.
void icmp_input(struct ip_iface *iface, ip_addr_t src, ip_addr_t dst,
                uchar *data, int len);

// Send an echo request to dst and wait up to timeout ticks for the reply.
// Return the round-trip time in ticks, or -1 if no reply came.
int icmp_ping(ip_addr_t dst, int seq, int timeout);

// Report an error about a datagram that came in from dst to src.
// datagram holds its IP header and at least the first 8 bytes of its
// payload (RFC 792), so the sender can tell which datagram failed.
void icmp_error(uchar type, uchar code, ip_addr_t src, ip_addr_t dst,
                uchar *datagram, int len);

#endif
