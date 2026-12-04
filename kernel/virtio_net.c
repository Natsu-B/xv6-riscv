// Modern VirtIO MMIO Ethernet driver for QEMU.

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "virtio.h"
#include "memlayout.h"
#include "net/net.h"

// with VIRTIO_F_VERSION_1, the header always includes num_buffers.
struct virtio_net_hdr {
  uint8 flags;
  uint8 gso_type;
  uint16 hdr_len;
  uint16 gso_size;
  uint16 csum_start;
  uint16 csum_offset;
  uint16 num_buffers;
};

struct net_packet {
  struct virtio_net_hdr hdr;
  uchar frame[NET_FRAME_MAX];
};

static struct {
  struct netdev dev;
  struct virtio_mmio mmio;

  // rx.lock also protects rx_dma[].
  struct virtio_queue rx;
  struct virtio_queue tx;

  // DMA buffers, indexed by the head of the descriptor chain.
  struct net_packet rx_dma[NUM];
  struct net_packet tx_dma[NUM];
} net;

// give rx_dma[head] to the device. caller holds rx.lock
// and calls virtq_notify() afterwards.
static void
post_rx(int head)
{
  struct virtq_buf buf = {
    .addr = (uint64)&net.rx_dma[head],
    .len = sizeof(net.rx_dma[head]),
    .write = 1,
  };

  virtq_publish(&net.rx, head, &buf, 1);
}

static int
virtio_net_xmit(struct netdev *dev, int user_src, uint64 src, int len)
{
  struct virtio_queue *q = &net.tx;

  acquire(&q->lock);
  int head = virtq_alloc_chain(q, 1);
  release(&q->lock);

  if (head < 0)
    return -1;

  // the chain is not visible to the device until it is published,
  // so tx_dma[head] can be filled without holding the lock.
  struct net_packet *packet = &net.tx_dma[head];

  memset(&packet->hdr, 0, sizeof(packet->hdr));
  if (either_copyin(packet->frame, user_src, src, len) < 0) {
    acquire(&q->lock);
    virtq_free_chain(q, head);
    release(&q->lock);
    return -1;
  }

  struct virtq_buf buf = {
    .addr = (uint64)packet,
    .len = sizeof(packet->hdr) + len,
    .write = 0,
  };

  acquire(&q->lock);
  virtq_publish(q, head, &buf, 1);
  virtq_notify(q);
  release(&q->lock);

  return 0;
}

void
virtio_net_init(void)
{
  net.mmio.base = VIRTIO1;
  net.mmio.device_id = 1;
  net.mmio.features0 = 1U << VIRTIO_NET_F_MAC;
  net.mmio.features1 = 1U << (VIRTIO_F_VERSION_1 - 32);
  virtio_mmio_init(&net.mmio);
  virtio_mmio_read_config(&net.mmio, 0, net.dev.mac, sizeof(net.dev.mac));

  // register before the device can interrupt.
  net.dev.name = "eth0";
  net.dev.xmit = virtio_net_xmit;
  netdev_register(&net.dev);

  virtq_init(&net.mmio, &net.rx, 0);
  virtq_init(&net.mmio, &net.tx, 1);

  // fill the receive queue before DRIVER_OK.
  // the device must not be notified until DRIVER_OK is set.
  acquire(&net.rx.lock);
  for (int i = 0; i < NUM; i++) {
    int head = virtq_alloc_chain(&net.rx, 1);
    if (head < 0)
      panic("virtio_net_init: RX descriptors");
    post_rx(head);
  }
  release(&net.rx.lock);

  virtio_mmio_ready(&net.mmio);

  virtq_notify(&net.rx);
}

void
virtio_net_intr(void)
{
  int head;
  uint32 len;

  virtio_mmio_intr_ack(&net.mmio);

  acquire(&net.tx.lock);
  while ((head = virtq_get_used(&net.tx, 0)) >= 0)
    virtq_free_chain(&net.tx, head);
  release(&net.tx.lock);

  acquire(&net.rx.lock);
  int posted = 0;
  while ((head = virtq_get_used(&net.rx, &len)) >= 0) {
    struct net_packet *packet = &net.rx_dma[head];

    // netdev_rx() drops malformed frames, and frames that do not fit.
    if (len >= sizeof(packet->hdr))
      netdev_rx(&net.dev, 0, (uint64)packet->frame, len - sizeof(packet->hdr));

    // reuse the same buffer for the next frame.
    post_rx(head);
    posted = 1;
  }
  if (posted)
    virtq_notify(&net.rx);
  release(&net.rx.lock);
}
