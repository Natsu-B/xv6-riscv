#ifndef XV6_NET_UDP_H
#define XV6_NET_UDP_H

#include "ip.h"

// a UDP endpoint: a local port, and the datagrams received on it.
struct udp_pcb;

// Called by ip_input() with the UDP datagram in an IP datagram from src
// to dst. Return -1 if no PCB is bound to its destination port.
int udp_input(ip_addr_t src, ip_addr_t dst, uchar *data, int len);

// Return a new PCB, not bound to a port yet, or 0 if there are too many.
struct udp_pcb *udp_open(void);

// Receive datagrams sent to addr:port. addr may be IP_ADDR_ANY for all
// addresses, and port may be 0 to pick a free one. Return -1 if the
// port is taken.
int udp_bind(struct udp_pcb *pcb, ip_addr_t addr, uint16 port);

// Send len bytes at src to dst:port. Binds pcb to a free port if needed.
// src is a user address if user_src is 1. Return len, or -1.
int udp_sendto(struct udp_pcb *pcb, int user_src, uint64 src, int len,
               ip_addr_t dst, uint16 port);

// Wait for a datagram and copy up to len bytes of it to dst; the rest is
// discarded. Its sender is stored in *src and *port. dst is a user
// address if user_dst is 1. Return the number of bytes copied, or -1.
int udp_recvfrom(struct udp_pcb *pcb, int user_dst, uint64 dst, int len,
                 ip_addr_t *src, uint16 *port);

// Free pcb and the datagrams queued on it.
void udp_close(struct udp_pcb *pcb);

#endif
