//
// raw Ethernet frame system calls, for debugging the network driver.
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "net/net.h"

uint64
sys_netsend(void)
{
  uint64 frame;
  int len;

  argaddr(0, &frame);
  argint(1, &len);

  return virtio_net_send(1, frame, len);
}

uint64
sys_netrecv(void)
{
  uint64 frame;
  int capacity;

  argaddr(0, &frame);
  argint(1, &capacity);

  return virtio_net_recv(1, frame, capacity);
}

uint64
sys_netmac(void)
{
  uint64 dst;
  uchar mac[NET_MAC_LEN];

  argaddr(0, &dst);

  virtio_net_mac(mac);
  if (either_copyout(1, dst, mac, sizeof(mac)) < 0)
    return -1;
  return 0;
}
