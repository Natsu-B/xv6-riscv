#ifndef XV6_NET_H
#define XV6_NET_H

#define NET_MAC_LEN   6
#define NET_FRAME_MAX 1518
#define NET_RXQ_LEN   16 // received frames queued per device
#define NNETDEV       4

#define ETHER_HEADER_LEN  14
#define ETHER_PAYLOAD_MAX 1500

#define ETHER_TYPE_IP  0x0800
#define ETHER_TYPE_ARP 0x0806

#define NET_EVENT_RX    (1U << 0)
#define NET_EVENT_TIMER (1U << 1)

// network byte order is big-endian; RISC-V is little-endian.
static inline uint16
hton16(uint16 x)
{
  return (x << 8) | (x >> 8);
}

static inline uint32
hton32(uint32 x)
{
  return ((uint32)hton16(x) << 16) | hton16(x >> 16);
}

#define ntoh16 hton16
#define ntoh32 hton32

struct ether_hdr {
  uchar dst[NET_MAC_LEN];
  uchar src[NET_MAC_LEN];
  uint16 type; // network byte order
} __attribute__((packed));

// a queue of received frames.
struct net_rxq {
  struct spinlock lock;
  int head;
  int count;

  uint64 dropped; // frames that did not fit

  struct {
    int len;
    uchar frame[NET_FRAME_MAX];
  } ent[NET_RXQ_LEN];
};

struct netdev {
  char *name;
  int index;
  uchar mac[NET_MAC_LEN];

  // Queue a frame for transmission. Return -1 if it cannot be queued.
  // len is already checked by netdev_send().
  int (*xmit)(struct netdev *dev, int user_src, uint64 src, int len);

  struct net_rxq rxq; // received frames, waiting for the network worker
  struct net_rxq tap; // copies of the frames the worker took, for netrecv()
};

// Called by drivers at boot, before other harts start.
void netdev_register(struct netdev *dev);

// Return the device with the given index, or 0.
struct netdev *netdev_get(int index);

// Send an Ethernet frame. Return -1 if it cannot be queued.
// The frame is a user address if user_src is 1, a kernel address otherwise.
int netdev_send(struct netdev *dev, int user_src, uint64 src, int len);

// Called by drivers to queue a received frame for netdev_recv().
// Return -1 if the frame is dropped.
int netdev_rx(struct netdev *dev, int user_src, uint64 src, int len);

// Return the frame length, 0 if none is ready, or -1 if capacity is too small
// or the copy fails. A frame that is not copied stays queued for a later call.
// dst is a user address if user_dst is 1, a kernel address otherwise.
int netdev_recv(struct netdev *dev, int user_dst, uint64 dst, int capacity);

// Called by the network worker to keep a copy of a received frame for
// netdev_tap_recv(). If the tap is full, the oldest frame is dropped.
void netdev_tap(struct netdev *dev, uchar *frame, int len);

// Like netdev_recv(), but reads the copies kept by netdev_tap().
int netdev_tap_recv(struct netdev *dev, int user_dst, uint64 dst, int capacity);

void net_notify(uint events);

// ether.c

// Called by the network worker with a frame taken from dev.
void ether_input(struct netdev *dev, uchar *frame, int len);

// Send len bytes of payload to dst. The payload starts at
// frame + ETHER_HEADER_LEN; the header is written in front of it.
// Return -1 if the frame cannot be queued.
int ether_output(struct netdev *dev, uint16 type, const uchar *dst,
                 uchar *frame, int len);

#endif
