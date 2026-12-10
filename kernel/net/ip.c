#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "net.h"

// addresses set at boot. QEMU's user network gives the guest 10.0.2.15/24.
static struct {
  int dev; // netdev index
  ip_addr_t addr;
  ip_addr_t netmask;
} ip_config[] = {
  {0, IP_ADDR(127, 0, 0, 1), IP_ADDR(255, 0, 0, 0)},     // lo
  {1, IP_ADDR(10, 0, 2, 15), IP_ADDR(255, 255, 255, 0)}, // eth0
};

// indexed by netdev index. written by ip_init() before the network worker
// starts and only read after that, so it needs no lock.
static struct ip_iface ip_ifaces[NNETDEV];

#define IP_IS_LOOPBACK(a)                                                      \
  (((a) & IP_ADDR(255, 0, 0, 0)) == IP_ADDR(127, 0, 0, 0))
#define IP_IS_MULTICAST(a)                                                     \
  (((a) & IP_ADDR(240, 0, 0, 0)) == IP_ADDR(224, 0, 0, 0))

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
  }
}

static struct ip_iface *
ip_iface_get(struct netdev *dev)
{
  struct ip_iface *iface = &ip_ifaces[dev->index];

  return iface->dev ? iface : 0;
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

  switch (hdr->protocol) {
  case IP_PROTOCOL_ICMP:
    break;
  case IP_PROTOCOL_TCP:
    break;
  case IP_PROTOCOL_UDP:
    break;
  default:
    break;
  }
}
