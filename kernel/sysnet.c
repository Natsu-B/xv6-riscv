//
// raw Ethernet frame system calls, for debugging network devices.
// the first argument is the device index: 0 is lo, 1 is eth0.
// netrecv() reads copies of the frames the network worker received.
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "net/net.h"
#include "net/ether.h"
#include "net/ip.h"
#include "net/icmp.h"

static struct netdev *
argnetdev(int n)
{
  int index;

  argint(n, &index);
  return netdev_get(index);
}

uint64
sys_netsend(void)
{
  struct netdev *dev;
  uint64 frame;
  int len;

  if ((dev = argnetdev(0)) == 0)
    return -1;
  argaddr(1, &frame);
  argint(2, &len);

  return netdev_send(dev, 1, frame, len);
}

uint64
sys_netrecv(void)
{
  struct netdev *dev;
  uint64 frame;
  int capacity;

  if ((dev = argnetdev(0)) == 0)
    return -1;
  argaddr(1, &frame);
  argint(2, &capacity);

  return netdev_tap_recv(dev, 1, frame, capacity);
}

uint64
sys_netmac(void)
{
  struct netdev *dev;
  uint64 dst;

  if ((dev = argnetdev(0)) == 0)
    return -1;
  argaddr(1, &dst);

  if (either_copyout(1, dst, dev->mac, sizeof(dev->mac)) < 0)
    return -1;
  return 0;
}

// ping(addr, seq, timeout): send an ICMP echo request to addr, an IPv4
// address in network byte order, and wait up to timeout ticks.
// return the round-trip time in ticks, or -1.
uint64
sys_ping(void)
{
  int addr, seq, timeout;

  argint(0, &addr);
  argint(1, &seq);
  argint(2, &timeout);

  return icmp_ping((ip_addr_t)addr, seq, timeout);
}
