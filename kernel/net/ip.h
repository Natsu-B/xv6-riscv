#ifndef XV6_NET_IP_H
#define XV6_NET_IP_H

#include "net.h"
#include "ether.h"

typedef uint32 ip_addr_t; // network byte order

// the address a.b.c.d, in network byte order on a little-endian CPU.
#define IP_ADDR(a, b, c, d)                                                    \
  ((ip_addr_t)(a) | (ip_addr_t)(b) << 8 | (ip_addr_t)(c) << 16 |               \
   (ip_addr_t)(d) << 24)

#define IP_ADDR_ANY       IP_ADDR(0, 0, 0, 0)
#define IP_ADDR_BROADCAST IP_ADDR(255, 255, 255, 255)

#define IP_VERSION_4    4
#define IP_HDR_SIZE_MIN 20
#define IP_HDR_SIZE_MAX 60

#define IP_PROTOCOL_ICMP 1
#define IP_PROTOCOL_TCP  6
#define IP_PROTOCOL_UDP  17

// the IPv4 address of a device.
struct ip_iface {
  struct netdev *dev; // 0 if the device has no address
  ip_addr_t addr;
  ip_addr_t netmask;
  ip_addr_t broadcast; // addr | ~netmask
};

// Return the address of dev, or 0 if it has none.
struct ip_iface *ip_iface_get(struct netdev *dev);

// Return the address ip_output() sends from to reach dst,
// or IP_ADDR_ANY if there is no route.
ip_addr_t ip_route_src(ip_addr_t dst);

// Called by ether_input() with the payload of an IPv4 frame from dev.
// data points into the worker's frame buffer and is only valid during
// the call. len may include Ethernet padding past the IP datagram.
void ip_input(struct netdev *dev, uchar *data, int len);

// room in front of the payload for the IP and Ethernet headers.
#define IP_HEADROOM (ETHER_HEADER_LEN + IP_HDR_SIZE_MIN)

// Send len bytes of payload to dst. The payload starts at
// frame + IP_HEADROOM; the headers are written in front of it.
// src is IP_ADDR_ANY to use the address of the outgoing device.
// Return -1 if there is no route, or the datagram cannot be sent.
int ip_output(uchar protocol, uchar *frame, int len, ip_addr_t src,
              ip_addr_t dst);

#endif
