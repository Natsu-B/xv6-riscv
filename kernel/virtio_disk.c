//
// driver for qemu's virtio disk device.
// uses qemu's mmio interface to virtio.
//
// qemu ... -drive file=fs.img,if=none,format=raw,id=x0 -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"
#include "virtio.h"

static struct {
  struct virtio_mmio mmio;

  // queue.lock also protects slot[] and b->disk.
  struct virtio_queue queue;

  // per-request state, indexed by the head of the descriptor chain.
  // one-for-one with descriptors, for convenience.
  struct {
    struct virtio_blk_req req;
    struct buf *b;
    uchar status;
  } slot[NUM];
} disk;

void
virtio_disk_init(void)
{
  disk.mmio.base = VIRTIO0;
  disk.mmio.device_id = 2;
  disk.mmio.features0 = 0;
  disk.mmio.features1 = 1U << (VIRTIO_F_VERSION_1 - 32);

  virtio_mmio_init(&disk.mmio);

  virtq_init(&disk.mmio, &disk.queue, 0);

  virtio_mmio_ready(&disk.mmio);
}

void
virtio_disk_rw(struct buf *b, int write)
{
  struct virtio_queue *q = &disk.queue;
  int head;

  acquire(&q->lock);

  // the spec's Section 5.2 says that legacy block operations use
  // three descriptors: one for type/reserved/sector, one for the
  // data, one for a 1-byte status result.
  while ((head = virtq_alloc_chain(q, 3)) < 0) {
    sleep_prepare(q);
    release(&q->lock);

    sleep();

    acquire(&q->lock);
  }

  struct virtio_blk_req *req = &disk.slot[head].req;

  req->type = write ? VIRTIO_BLK_T_OUT : VIRTIO_BLK_T_IN;
  req->reserved = 0;
  req->sector = (uint64)b->blockno * (BSIZE / 512);

  disk.slot[head].status = 0xff; // device writes 0 on success

  // record struct buf for virtio_disk_intr().
  disk.slot[head].b = b;
  b->disk = 1;

  struct virtq_buf bufs[] = {
    {
      .addr = (uint64)req,
      .len = sizeof(*req),
      .write = 0,
    },
    {
      .addr = (uint64)b->data,
      .len = BSIZE,
      .write = !write,
    },
    {
      .addr = (uint64)&disk.slot[head].status,
      .len = 1,
      .write = 1,
    },
  };

  virtq_publish(q, head, bufs, 3);
  virtq_notify(q);

  // wait for virtio_disk_intr() to say request has finished.
  while (b->disk == 1) {
    sleep_prepare(b);
    release(&q->lock);

    sleep();

    acquire(&q->lock);
  }

  if (disk.slot[head].status != 0)
    panic("virtio disk status");

  disk.slot[head].b = 0;
  virtq_free_chain(q, head);

  // wake up requests waiting for descriptors.
  wakeup(q);

  release(&q->lock);
}

void
virtio_disk_intr(void)
{
  struct virtio_queue *q = &disk.queue;
  int head;

  acquire(&q->lock);

  // the device won't raise another interrupt until we tell it
  // we've seen this interrupt. this may race with the device
  // adding new entries to the used ring, in which case we
  // process them now and find nothing in the next interrupt.
  virtio_mmio_intr_ack(&disk.mmio);

  while ((head = virtq_get_used(q, 0)) >= 0) {
    struct buf *b = disk.slot[head].b;

    b->disk = 0; // disk is done with buf
    wakeup(b);
  }

  release(&q->lock);
}
