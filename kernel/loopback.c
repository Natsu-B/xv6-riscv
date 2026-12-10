//
// loopback network device: every frame sent is received again.
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "net/net.h"

static struct netdev lo;

static int
loopback_xmit(struct netdev *dev, int user_src, uint64 src, int len)
{
  return netdev_rx(dev, user_src, src, len);
}

void
loopback_init(void)
{
  lo.name = "lo";
  lo.flags = NETDEV_NOARP;
  lo.xmit = loopback_xmit;
  netdev_register(&lo);
}
