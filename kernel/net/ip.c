#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "net.h"
#include "ether.h"
#include "ip.h"
#include "icmp.h"
#include "arp.h"
#include "udp.h"

#define IP_FLAG_DF     0x4000 // don't fragment
#define IP_FLAG_MF     0x2000 // more fragments
#define IP_OFFSET_MASK 0x1fff // fragment offset, in 8-byte units

// the header follows the 14-byte Ethernet header, so it is not 4-byte
// aligned. packed makes the compiler read the fields byte by byte.
struct ip_hdr {
  uchar vhl;      // version (high 4 bits), header length in words (low 4)
  uchar tos;      // type of service
  uint16 total;   // header and payload length in bytes
  uint16 id;      // identifies the fragments of one datagram
  uint16 offset;  // flags (high 3 bits), fragment offset (low 13)
  uchar ttl;      // time to live
  uchar protocol; // IP_PROTOCOL_*
  uint16 sum;     // header checksum
  ip_addr_t src;
  ip_addr_t dst;
  uchar options[]; // up to IP_HDR_SIZE_MAX - IP_HDR_SIZE_MIN bytes
} __attribute__((packed));

#define IP_HDR_VERSION(hdr) ((hdr)->vhl >> 4)
#define IP_HDR_LEN(hdr)     (((hdr)->vhl & 0x0f) * 4)

// addresses set at boot. QEMU's user network gives the guest 10.0.2.15/24.
static struct {
  int dev; // netdev index
  ip_addr_t addr;
  ip_addr_t netmask;
} ip_config[] = {
  {0, IP_ADDR(127, 0, 0, 1), IP_ADDR(255, 0, 0, 0)},     // lo
  {1, IP_ADDR(10, 0, 2, 15), IP_ADDR(255, 255, 255, 0)}, // eth0
};

// routes besides those to the networks of the devices.
static struct {
  ip_addr_t network;
  ip_addr_t netmask;
  ip_addr_t gateway;
  int dev; // netdev index
} ip_route_config[] = {
  // everything else goes through QEMU's gateway.
  {IP_ADDR_ANY, IP_ADDR_ANY, IP_ADDR(10, 0, 2, 2), 1},
};

#define NROUTE 8
#define IP_TTL 64

struct ip_route {
  ip_addr_t network;
  ip_addr_t netmask;
  ip_addr_t gateway; // IP_ADDR_ANY to deliver to dst directly
  struct ip_iface *iface;
};

// written by ip_init() before the network worker starts and only read
// after that, so they need no lock.
static struct ip_iface ip_ifaces[NNETDEV]; // indexed by netdev index
static struct ip_route ip_routes[NROUTE];
static int nroute;

static uint ip_id; // id of the next datagram sent

#define IP_IS_LOOPBACK(a)                                                      \
  (((a) & IP_ADDR(255, 0, 0, 0)) == IP_ADDR(127, 0, 0, 0))
#define IP_IS_MULTICAST(a)                                                     \
  (((a) & IP_ADDR(240, 0, 0, 0)) == IP_ADDR(224, 0, 0, 0))

struct ip_iface *
ip_iface_get(struct netdev *dev)
{
  struct ip_iface *iface = &ip_ifaces[dev->index];

  return iface->dev ? iface : 0;
}

static void
ip_route_add(ip_addr_t network, ip_addr_t netmask, ip_addr_t gateway,
             struct ip_iface *iface)
{
  if (nroute >= NROUTE)
    panic("ip_route_add: too many routes");

  struct ip_route *route = &ip_routes[nroute++];
  route->network = network & netmask;
  route->netmask = netmask;
  route->gateway = gateway;
  route->iface = iface;
}

void
ip_init(void)
{
  for (int i = 0; i < NELEM(ip_config); i++) {
    struct netdev *dev = netdev_get(ip_config[i].dev);
    if (dev == 0)
      panic("ip_init: no device");

    struct ip_iface *iface = &ip_ifaces[dev->index];
    iface->dev = dev;
    iface->addr = ip_config[i].addr;
    iface->netmask = ip_config[i].netmask;
    iface->broadcast = iface->addr | ~iface->netmask;

    // hosts on the device's network are reached directly.
    ip_route_add(iface->addr, iface->netmask, IP_ADDR_ANY, iface);
  }

  for (int i = 0; i < NELEM(ip_route_config); i++) {
    struct netdev *dev = netdev_get(ip_route_config[i].dev);
    if (dev == 0 || ip_iface_get(dev) == 0)
      panic("ip_init: no device for route");

    ip_route_add(ip_route_config[i].network, ip_route_config[i].netmask,
                 ip_route_config[i].gateway, ip_iface_get(dev));
  }
}

// return the route to dst with the longest netmask, or 0.
static struct ip_route *
ip_route_lookup(ip_addr_t dst)
{
  struct ip_route *best = 0;

  for (int i = 0; i < nroute; i++) {
    struct ip_route *route = &ip_routes[i];
    if ((dst & route->netmask) != route->network)
      continue;
    // netmasks are in network byte order; compare them in host order.
    if (best == 0 || ntoh32(route->netmask) > ntoh32(best->netmask))
      best = route;
  }

  return best;
}

void
ip_input(struct netdev *dev, uchar *data, int len)
{
  struct ip_hdr *hdr = (struct ip_hdr *)data;

  if (len < IP_HDR_SIZE_MIN)
    return;

  // the checksum covers hlen bytes, so check hlen before summing them.
  int hlen = IP_HDR_LEN(hdr);
  int total = ntoh16(hdr->total);
  if (IP_HDR_VERSION(hdr) != IP_VERSION_4 || hlen < IP_HDR_SIZE_MIN ||
      hlen > len || hlen > total || total > len)
    return;

  // a header with a correct checksum sums to 0.
  if (cksum16(hdr, hlen, 0) != 0)
    return;

  // fragments are not reassembled. a fragment has MF set, or a nonzero
  // offset if it is the last one.
  if (ntoh16(hdr->offset) & (IP_FLAG_MF | IP_OFFSET_MASK))
    return;

  // accept only datagrams sent to the address of the device they came in
  // on, or broadcast on its network (the strong host model of RFC 1122).
  struct ip_iface *iface = ip_iface_get(dev);
  if (iface == 0)
    return;
  ip_addr_t dst = hdr->dst;
  if (dst != iface->addr && dst != iface->broadcast && dst != IP_ADDR_BROADCAST)
    return;

  // a reply to a broadcast or multicast source would reach every host.
  // loopback addresses must not appear outside lo.
  ip_addr_t src = hdr->src;
  if (src == IP_ADDR_BROADCAST || src == iface->broadcast ||
      IP_IS_MULTICAST(src) ||
      (IP_IS_LOOPBACK(src) && !IP_IS_LOOPBACK(iface->addr)))
    return;

  int code = -1; // ICMP_CODE_* to report, if any
  switch (hdr->protocol) {
  case IP_PROTOCOL_ICMP:
    icmp_input(iface, src, dst, data + hlen, total - hlen);
    break;
  case IP_PROTOCOL_UDP:
    if (udp_input(src, dst, data + hlen, total - hlen) < 0)
      code = ICMP_CODE_PORT_UNREACH;
    break;
  default:
    code = ICMP_CODE_PROTO_UNREACH;
    break;
  }

  // RFC 1122 3.2.2: no errors about broadcasts, or a broadcast would make
  // every host answer at once.
  if (code >= 0 && dst == iface->addr) {
    int n = total - hlen < 8 ? total : hlen + 8;
    icmp_error(ICMP_TYPE_DEST_UNREACH, code, dst, src, data, n);
  }
}

ip_addr_t
ip_route_src(ip_addr_t dst)
{
  struct ip_route *route = ip_route_lookup(dst);

  return route ? route->iface->addr : IP_ADDR_ANY;
}

int
ip_output(uchar protocol, uchar *frame, int len, ip_addr_t src, ip_addr_t dst)
{
  // datagrams are not fragmented.
  if (len < 0 || IP_HDR_SIZE_MIN + len > ETHER_PAYLOAD_MAX)
    return -1;

  // the limited broadcast does not say which device to send on.
  if (dst == IP_ADDR_BROADCAST)
    return -1;

  struct ip_route *route = ip_route_lookup(dst);
  if (route == 0)
    return -1;
  struct ip_iface *iface = route->iface;
  struct netdev *dev = iface->dev;

  // a datagram to the device's own address would leave the host,
  // and lo does not accept it either.
  if (dst == iface->addr && !(dev->flags & NETDEV_NOARP))
    return -1;

  if (src == IP_ADDR_ANY)
    src = iface->addr;
  else if (src != iface->addr)
    return -1;

  ip_addr_t nexthop = route->gateway != IP_ADDR_ANY ? route->gateway : dst;
  uchar ha[NET_MAC_LEN];
  const uchar *mac;
  if (dev->flags & NETDEV_NOARP)
    mac = dev->mac;
  else if (nexthop == iface->broadcast)
    mac = ether_broadcast;
  else if (arp_resolve(iface, nexthop, ha) == 0)
    mac = ha;
  else
    return -1; // the datagram is lost; the caller may send it again.

  struct ip_hdr *hdr = (struct ip_hdr *)(frame + ETHER_HEADER_LEN);
  hdr->vhl = (IP_VERSION_4 << 4) | (IP_HDR_SIZE_MIN / 4);
  hdr->tos = 0;
  hdr->total = hton16(IP_HDR_SIZE_MIN + len);
  hdr->id = hton16(__atomic_fetch_add(&ip_id, 1, __ATOMIC_RELAXED));
  hdr->offset = 0;
  hdr->ttl = IP_TTL;
  hdr->protocol = protocol;
  hdr->sum = 0;
  hdr->src = src;
  hdr->dst = dst;
  hdr->sum = hton16(cksum16(hdr, IP_HDR_SIZE_MIN, 0));

  return ether_output(dev, ETHER_TYPE_IP, mac, frame, IP_HDR_SIZE_MIN + len);
}
