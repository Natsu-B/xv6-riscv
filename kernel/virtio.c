//
// common driver for qemu's virtio mmio interface
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "virtio.h"

#define R(v, r) ((volatile uint32 *)((v)->base + (r)))

// feature bits 24 to 49 belong to the transport and the virtqueue;
// the rest are device-specific. drivers may only request transport
// features that this file implements.
#define VIRTIO_F0_TRANSPORT_MASK 0xff000000U
#define VIRTIO_F1_TRANSPORT_MASK 0x0003ffffU
#define VIRTIO_F1_SUPPORTED      (1U << (VIRTIO_F_VERSION_1 - 32))

static inline uint32
mmio_read(struct virtio_mmio *virtio, uint32 reg)
{
  io_fence();
  uint32 value = *R(virtio, reg);
  io_fence();
  return value;
}

static inline void
mmio_write(struct virtio_mmio *virtio, uint32 reg, uint32 value)
{
  io_fence();
  *R(virtio, reg) = value;
  io_fence();
}

void
virtio_mmio_init(struct virtio_mmio *virtio)
{
  if (!(virtio->features1 & (1U << (VIRTIO_F_VERSION_1 - 32))))
    panic("virtio: VERSION_1 required");
  if ((virtio->features0 & VIRTIO_F0_TRANSPORT_MASK) ||
      (virtio->features1 & VIRTIO_F1_TRANSPORT_MASK & ~VIRTIO_F1_SUPPORTED))
    panic("virtio: unsupported transport feature");

  uint32 status = 0;
  if (mmio_read(virtio, VIRTIO_MMIO_MAGIC_VALUE) != 0x74726976 ||
      mmio_read(virtio, VIRTIO_MMIO_VERSION) != 2 ||
      mmio_read(virtio, VIRTIO_MMIO_DEVICE_ID) != virtio->device_id ||
      mmio_read(virtio, VIRTIO_MMIO_VENDOR_ID) != 0x554d4551) {
    panic("virtio: unexpected MMIO device");
  }

  // reset device
  mmio_write(virtio, VIRTIO_MMIO_STATUS, 0); // 2.4 Device Reset

  while (mmio_read(virtio, VIRTIO_MMIO_STATUS) != 0)
    ;

  // 2.1 Device Status bit
  // set ACKNOWLEDGE status bit
  status |= VIRTIO_CONFIG_S_ACKNOWLEDGE;
  mmio_write(virtio, VIRTIO_MMIO_STATUS, status);

  // set DRIVER status bit
  status |= VIRTIO_CONFIG_S_DRIVER;
  mmio_write(virtio, VIRTIO_MMIO_STATUS, status);

  // negotiate features
  mmio_write(virtio, VIRTIO_MMIO_DEVICE_FEATURES_SEL, 0);
  mmio_write(virtio, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 0);
  uint32 features = mmio_read(virtio, VIRTIO_MMIO_DEVICE_FEATURES);
  if ((features & virtio->features0) != virtio->features0)
    panic("some virtio features are required but not supported");
  mmio_write(virtio, VIRTIO_MMIO_DRIVER_FEATURES, virtio->features0);
  mmio_write(virtio, VIRTIO_MMIO_DEVICE_FEATURES_SEL, 1);
  mmio_write(virtio, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 1);
  features = mmio_read(virtio, VIRTIO_MMIO_DEVICE_FEATURES);
  if ((features & virtio->features1) != virtio->features1)
    panic("some virtio features are required but not supported");
  mmio_write(virtio, VIRTIO_MMIO_DRIVER_FEATURES, virtio->features1);

  // tell device that feature negotiation is complete.
  status |= VIRTIO_CONFIG_S_FEATURES_OK;
  mmio_write(virtio, VIRTIO_MMIO_STATUS, status);

  status = mmio_read(virtio, VIRTIO_MMIO_STATUS);
  if (!(status & VIRTIO_CONFIG_S_FEATURES_OK))
    panic("virtio: FEATURES_OK unset");
}

void
virtq_init(struct virtio_mmio *virtio, struct virtio_queue *queue, int index)
{
  queue->mmio = virtio;
  queue->index = index;
  queue->used_idx = 0;
  initlock(&queue->lock, "virtqueue");
  memset(queue->free, 1, sizeof(queue->free));
  memset(queue->state, VIRTQ_FREE, sizeof(queue->state));

  // initialize queue.
  mmio_write(virtio, VIRTIO_MMIO_QUEUE_SEL, queue->index);

  // ensure queue is not in use.
  if (mmio_read(virtio, VIRTIO_MMIO_QUEUE_READY))
    panic("virtq_init: queue already ready");

  // check maximum queue size.
  uint32 max = mmio_read(virtio, VIRTIO_MMIO_QUEUE_NUM_MAX);
  if (max == 0)
    panic("virtq_init: queue unavailable");
  if (max < NUM)
    panic("virtq_init: queue too small");

  // allocate and zero queue memory.
  uint32 desc_size = sizeof(struct virtq_desc) * NUM;
  uint32 avail_size = 6 + 2 * NUM;
  uint32 used_size = 6 + 8 * NUM;
  queue->desc = kmalloc(desc_size);
  queue->avail = kmalloc(avail_size);
  queue->used = kmalloc(used_size);
  if (!queue->desc || !queue->avail || !queue->used)
    panic("virtq_init: kmalloc");
  memset(queue->desc, 0, desc_size);
  memset(queue->avail, 0, avail_size);
  memset(queue->used, 0, used_size);

  // set queue size.
  mmio_write(virtio, VIRTIO_MMIO_QUEUE_NUM, NUM);

  // write physical addresses.
  mmio_write(virtio, VIRTIO_MMIO_QUEUE_DESC_LOW, (uint32)(uint64)queue->desc);
  mmio_write(virtio, VIRTIO_MMIO_QUEUE_DESC_HIGH, (uint64)queue->desc >> 32);
  mmio_write(virtio, VIRTIO_MMIO_DRIVER_DESC_LOW, (uint32)(uint64)queue->avail);
  mmio_write(virtio, VIRTIO_MMIO_DRIVER_DESC_HIGH, (uint64)queue->avail >> 32);
  mmio_write(virtio, VIRTIO_MMIO_DEVICE_DESC_LOW, (uint32)(uint64)queue->used);
  mmio_write(virtio, VIRTIO_MMIO_DEVICE_DESC_HIGH, (uint64)queue->used >> 32);

  // queue is ready.
  mmio_write(virtio, VIRTIO_MMIO_QUEUE_READY, 1);
}

void
virtio_mmio_ready(struct virtio_mmio *virtio)
{
  // tell device we're completely ready.
  uint32 status = mmio_read(virtio, VIRTIO_MMIO_STATUS);
  mmio_write(virtio, VIRTIO_MMIO_STATUS, status | VIRTIO_CONFIG_S_DRIVER_OK);
}

// acknowledge the interrupt and return its cause:
// bit 0 for used buffers, bit 1 for a configuration change.
uint32
virtio_mmio_intr_ack(struct virtio_mmio *virtio)
{
  uint32 status = mmio_read(virtio, VIRTIO_MMIO_INTERRUPT_STATUS) & 0x3;
  mmio_write(virtio, VIRTIO_MMIO_INTERRUPT_ACK, status);
  return status;
}

// read len bytes of the device-specific configuration space.
// uses byte accesses, so only for byte-sized fields such as a MAC address.
void
virtio_mmio_read_config(struct virtio_mmio *virtio, uint32 offset, uchar *dst,
                        uint32 len)
{
  volatile uchar *config =
    (volatile uchar *)(virtio->base + VIRTIO_MMIO_CONFIG + offset);
  uint32 generation;

  // retry if the device changed the configuration while we read it.
  do {
    generation = mmio_read(virtio, VIRTIO_MMIO_CONFIG_GENERATION);
    for (uint32 i = 0; i < len; i++)
      dst[i] = config[i];
  } while (generation != mmio_read(virtio, VIRTIO_MMIO_CONFIG_GENERATION));
}

// allocate a chain of n descriptors linked with VRING_DESC_F_NEXT.
// returns the head, or -1 if there are not enough free descriptors.
// the chain is not visible to the device until virtq_publish().
int
virtq_alloc_chain(struct virtio_queue *q, int n)
{
  int nfree = 0;
  int head = -1;
  int prev = -1;

  if (!holding(&q->lock))
    panic("virtq_alloc_chain: lock");
  if (n <= 0 || n > NUM)
    panic("virtq_alloc_chain: n");

  for (int i = 0; i < NUM; i++)
    nfree += q->free[i];
  if (nfree < n)
    return -1;

  for (int i = 0; i < NUM && n > 0; i++) {
    if (!q->free[i])
      continue;

    q->free[i] = 0;
    q->desc[i].flags = 0;
    q->desc[i].next = 0;

    if (prev < 0) {
      head = i;
    } else {
      q->desc[prev].flags = VRING_DESC_F_NEXT;
      q->desc[prev].next = i;
    }

    prev = i;
    n--;
  }

  q->state[head] = VIRTQ_ALLOCATED;

  return head;
}

static void
virtq_check_head(struct virtio_queue *q, int head, char *who)
{
  if (!holding(&q->lock))
    panic(who);
  if (head < 0 || head >= NUM || q->free[head] || q->state[head] == VIRTQ_FREE)
    panic(who);
}

// fill the chain at head with bufs and add it to the avail ring.
// n must match the length of the chain. the chain must be freshly
// allocated, or returned by virtq_get_used() for reuse.
// does not notify the device; call virtq_notify() afterwards.
void
virtq_publish(struct virtio_queue *q, int head, struct virtq_buf *bufs, int n)
{
  virtq_check_head(q, head, "virtq_publish");
  if (q->state[head] != VIRTQ_ALLOCATED && q->state[head] != VIRTQ_USED)
    panic("virtq_publish: state");

  int i = head;
  for (int k = 0; k < n; k++) {
    struct virtq_desc *d = &q->desc[i];
    int more = d->flags & VRING_DESC_F_NEXT;

    if (more != (k + 1 < n ? VRING_DESC_F_NEXT : 0))
      panic("virtq_publish: chain length");

    d->addr = bufs[k].addr;
    d->len = bufs[k].len;
    d->flags = more | (bufs[k].write ? VRING_DESC_F_WRITE : 0);

    i = d->next;
  }

  q->state[head] = VIRTQ_PUBLISHED;

  q->avail->ring[q->avail->idx % NUM] = head;

  io_fence();

  q->avail->idx++;
}

// tell the device that new buffers are in the avail ring.
// only allowed after DRIVER_OK.
void
virtq_notify(struct virtio_queue *q)
{
  mmio_write(q->mmio, VIRTIO_MMIO_QUEUE_NOTIFY, q->index);
}

// return the head of a chain completed by the device, or -1 if none.
// the chain stays allocated: the driver either frees it with
// virtq_free_chain() or reuses it with virtq_publish().
int
virtq_get_used(struct virtio_queue *q, uint32 *len)
{
  if (!holding(&q->lock))
    panic("virtq_get_used: lock");

  io_fence();

  if (q->used_idx == q->used->idx)
    return -1;

  io_fence();

  struct virtq_used_elem *e = &q->used->ring[q->used_idx % NUM];
  uint32 head = e->id;

  if (head >= NUM || q->state[head] != VIRTQ_PUBLISHED)
    panic("virtq_get_used: invalid head");

  if (len)
    *len = e->len;

  q->state[head] = VIRTQ_USED;
  q->used_idx++;

  return head;
}

// free a chain that is not owned by the device.
void
virtq_free_chain(struct virtio_queue *q, int head)
{
  virtq_check_head(q, head, "virtq_free_chain");
  if (q->state[head] == VIRTQ_PUBLISHED)
    panic("virtq_free_chain: published");

  q->state[head] = VIRTQ_FREE;

  int i = head;
  for (;;) {
    if (i < 0 || i >= NUM || q->free[i])
      panic("virtq_free_chain");

    int flags = q->desc[i].flags;
    int next = q->desc[i].next;

    memset(&q->desc[i], 0, sizeof(q->desc[i]));

    q->free[i] = 1;

    if (!(flags & VRING_DESC_F_NEXT))
      break;

    i = next;
  }
}
