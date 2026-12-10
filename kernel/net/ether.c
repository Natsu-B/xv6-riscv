//
// Ethernet: check the destination of received frames and pass them
// to the protocol named by their EtherType.
//

#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "net.h"
#include "ether.h"
#include "ip.h"
#include "arp.h"

struct ether_hdr {
  uchar dst[NET_MAC_LEN];
  uchar src[NET_MAC_LEN];
  uint16 type; // network byte order
} __attribute__((packed));

const uchar ether_broadcast[NET_MAC_LEN] = {
  0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
};

void
ether_input(struct netdev *dev, uchar *frame, int len)
{
  struct ether_hdr *hdr = (struct ether_hdr *)frame;

  if (len < ETHER_HEADER_LEN)
    return;

  // lo has an all-zero MAC, which the frames it carries are sent to.
  if (memcmp(hdr->dst, dev->mac, NET_MAC_LEN) != 0 &&
      memcmp(hdr->dst, ether_broadcast, NET_MAC_LEN) != 0)
    return;

  switch (ntoh16(hdr->type)) {
  case ETHER_TYPE_ARP:
    arp_input(dev, frame + ETHER_HEADER_LEN, len - ETHER_HEADER_LEN);
    break;
  case ETHER_TYPE_IP:
    ip_input(dev, frame + ETHER_HEADER_LEN, len - ETHER_HEADER_LEN);
    break;
  default:
    break;
  }
}

int
ether_output(struct netdev *dev, uint16 type, const uchar *dst, uchar *frame,
             int len)
{
  struct ether_hdr *hdr = (struct ether_hdr *)frame;

  if (len < 0 || len > ETHER_PAYLOAD_MAX)
    return -1;

  memmove(hdr->dst, dst, NET_MAC_LEN);
  memmove(hdr->src, dev->mac, NET_MAC_LEN);
  hdr->type = hton16(type);

  return netdev_send(dev, 0, (uint64)frame, ETHER_HEADER_LEN + len);
}
