//
// network devices, and the queues of frames they receive.
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "net/net.h"
#include "net/ether.h"

static struct netdev *netdevs[NNETDEV];
static int nnetdev;

void
netdev_register(struct netdev *dev)
{
  if (nnetdev >= NNETDEV)
    panic("netdev_register: too many devices");

  initlock(&dev->rxq.lock, dev->name);
  dev->rxq.head = 0;
  dev->rxq.count = 0;
  initlock(&dev->tap.lock, dev->name);
  dev->tap.head = 0;
  dev->tap.count = 0;

  dev->index = nnetdev;
  netdevs[nnetdev++] = dev;
}

struct netdev *
netdev_get(int index)
{
  if (index < 0 || index >= nnetdev)
    return 0;
  return netdevs[index];
}

int
netdev_send(struct netdev *dev, int user_src, uint64 src, int len)
{
  if (len < ETHER_HEADER_LEN || len > NET_FRAME_MAX)
    return -1;
  return dev->xmit(dev, user_src, src, len);
}

// Append a frame to q. If q is full, drop the oldest frame if overwrite
// is set, and the new frame otherwise.
static int
rxq_put(struct net_rxq *q, int user_src, uint64 src, int len, int overwrite)
{
  acquire(&q->lock);
  if (q->count == NET_RXQ_LEN) {
    q->dropped++;
    if (!overwrite) {
      release(&q->lock);
      return -1;
    }
    q->head = (q->head + 1) % NET_RXQ_LEN;
    q->count--;
  }

  int tail = (q->head + q->count) % NET_RXQ_LEN;
  if (either_copyin(q->ent[tail].frame, user_src, src, len) < 0) {
    release(&q->lock);
    return -1;
  }
  q->ent[tail].len = len;
  q->count++;
  release(&q->lock);

  return 0;
}

static int
rxq_get(struct net_rxq *q, int user_dst, uint64 dst, int capacity)
{
  acquire(&q->lock);
  if (q->count == 0) {
    release(&q->lock);
    return 0;
  }

  int len = q->ent[q->head].len;
  if (len > capacity ||
      either_copyout(user_dst, dst, q->ent[q->head].frame, len) < 0) {
    release(&q->lock);
    return -1;
  }

  q->head = (q->head + 1) % NET_RXQ_LEN;
  q->count--;
  release(&q->lock);

  return len;
}

int
netdev_rx(struct netdev *dev, int user_src, uint64 src, int len)
{
  if (len < ETHER_HEADER_LEN || len > NET_FRAME_MAX)
    return -1;
  if (rxq_put(&dev->rxq, user_src, src, len, 0) < 0)
    return -1;

  net_notify(NET_EVENT_RX);

  return 0;
}

int
netdev_recv(struct netdev *dev, int user_dst, uint64 dst, int capacity)
{
  return rxq_get(&dev->rxq, user_dst, dst, capacity);
}

void
netdev_tap(struct netdev *dev, uchar *frame, int len)
{
  rxq_put(&dev->tap, 0, (uint64)frame, len, 1);
}

int
netdev_tap_recv(struct netdev *dev, int user_dst, uint64 dst, int capacity)
{
  return rxq_get(&dev->tap, user_dst, dst, capacity);
}
