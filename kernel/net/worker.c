#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "../memlayout.h"
#include "net.h"
#include "ether.h"

#define RX_BUDGET 32 // frames taken from one device per wakeup

static struct spinlock event_lock;
static uint pending;

void
net_worker_init(void)
{
  initlock(&event_lock, "net_event");
}

void
net_notify(uint events)
{
  acquire(&event_lock);
  pending |= events;
  release(&event_lock);

  wakeup(&pending);
}

static uint
net_wait_events(void)
{
  uint events;

  acquire(&event_lock);

  while (pending == 0) {
    sleep_prepare(&pending);
    release(&event_lock);

    sleep();

    acquire(&event_lock);
  }

  events = pending;
  pending = 0;

  release(&event_lock);

  return events;
}

// take received frames from every device. at most RX_BUDGET frames
// are taken from a device, so a busy device cannot hold up other events.
static void
net_receive(void)
{
  // only the worker uses frame, so it need not be on the small kernel stack.
  static uchar frame[NET_FRAME_MAX];
  struct netdev *dev;

  for (int i = 0; (dev = netdev_get(i)) != 0; i++) {
    int n;
    for (n = 0; n < RX_BUDGET; n++) {
      int len = netdev_recv(dev, 0, (uint64)frame, sizeof(frame));
      if (len <= 0)
        break;

      netdev_tap(dev, frame, len);
      ether_input(dev, frame, len);
    }

    if (n == RX_BUDGET)
      net_notify(NET_EVENT_RX);
  }
}

static void
net_worker(void)
{
  for (;;) {
    uint events = net_wait_events();

    if (events & NET_EVENT_TIMER)
      ; // TODO

    if (events & NET_EVENT_RX)
      net_receive();
  }
}

void
net_worker_start(void)
{
  if (kthread_create("net", net_worker) < 0)
    panic("net_worker_start");
}
