#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "net.h"

void
ip_input(struct netdev *dev, uchar *data, int len)
{
  struct ip_hdr *hdr = (struct ip_hdr *)data;

  if (len < IP_HDR_SIZE_MIN)
    return;

  // the checksum covers hlen bytes, so check hlen before summing them.
  int hlen = IP_HDR_LEN(hdr);
  if (IP_HDR_VERSION(hdr) != IP_VERSION_4 || hlen < IP_HDR_SIZE_MIN ||
      hlen > len)
    return;

  // a header with a correct checksum sums to 0.
  if (cksum16(hdr, hlen, 0) != 0)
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
