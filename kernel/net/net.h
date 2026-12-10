#ifndef XV6_NET_H
#define XV6_NET_H

#define NET_MAC_LEN   6
#define NET_FRAME_MAX 1518
#define NET_RXQ_LEN   16 // received frames queued per device
#define NNETDEV       4

#define ETHER_HEADER_LEN  14
#define ETHER_PAYLOAD_MAX 1500

#define ETHER_TYPE_IP   0x0800
#define ETHER_TYPE_ARP  0x0806
#define ETHER_TYPE_IPV6 0x86DD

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

typedef uint32 ip_addr_t; // network byte order

// the address a.b.c.d, in network byte order on a little-endian CPU.
#define IP_ADDR(a, b, c, d)                                                    \
  ((ip_addr_t)(a) | (ip_addr_t)(b) << 8 | (ip_addr_t)(c) << 16 |               \
   (ip_addr_t)(d) << 24)

#define IP_ADDR_ANY       IP_ADDR(0, 0, 0, 0)
#define IP_ADDR_BROADCAST IP_ADDR(255, 255, 255, 255)

#define IP_VERSION_4    4
#define IP_HDR_SIZE_MIN 20
#define IP_HDR_SIZE_MAX 60

#define IP_PROTOCOL_ICMP 1
#define IP_PROTOCOL_TCP  6
#define IP_PROTOCOL_UDP  17

#define IP_FLAG_DF     0x4000 // don't fragment
#define IP_FLAG_MF     0x2000 // more fragments
#define IP_OFFSET_MASK 0x1fff // fragment offset, in 8-byte units

// the header follows the 14-byte Ethernet header, so it is not 4-byte
// aligned. packed makes the compiler read the fields byte by byte.
struct ip_hdr {
  uchar vhl;      // version (high 4 bits), header length in words (low 4)
  uchar tos;      // type of service
  uint16 total;   // header and payload length in bytes
  uint16 id;      // identifies the fragments of one datagram
  uint16 offset;  // flags (high 3 bits), fragment offset (low 13)
  uchar ttl;      // time to live
  uchar protocol; // IP_PROTOCOL_*
  uint16 sum;     // header checksum
  ip_addr_t src;
  ip_addr_t dst;
  uchar options[]; // up to IP_HDR_SIZE_MAX - IP_HDR_SIZE_MIN bytes
} __attribute__((packed));

#define IP_HDR_VERSION(hdr) ((hdr)->vhl >> 4)
#define IP_HDR_LEN(hdr)     (((hdr)->vhl & 0x0f) * 4)

// the IPv4 address of a device.
struct ip_iface {
  struct netdev *dev; // 0 if the device has no address
  ip_addr_t addr;
  ip_addr_t netmask;
  ip_addr_t broadcast; // addr | ~netmask
};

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

#define NETDEV_NOARP (1 << 0) // frames need no destination MAC (lo)

struct netdev {
  char *name;
  int index;
  int flags; // NETDEV_*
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

extern const uchar ether_broadcast[NET_MAC_LEN];

// Called by the network worker with a frame taken from dev.
void ether_input(struct netdev *dev, uchar *frame, int len);

// Send len bytes of payload to dst. The payload starts at
// frame + ETHER_HEADER_LEN; the header is written in front of it.
// Return -1 if the frame cannot be queued.
int ether_output(struct netdev *dev, uint16 type, const uchar *dst,
                 uchar *frame, int len);

// util.c

// Internet checksum, in host byte order: store it with hton16(), and
// check received data by testing that the sum over it is 0.
uint16 cksum16(const void *data, int len, uint32 init);

// ip.c

// Called by ether_input() with the payload of an IPv4 frame from dev.
// data points into the worker's frame buffer and is only valid during
// the call. len may include Ethernet padding past the IP datagram.
void ip_input(struct netdev *dev, uchar *data, int len);

// room in front of the payload for the IP and Ethernet headers.
#define IP_HEADROOM (ETHER_HEADER_LEN + IP_HDR_SIZE_MIN)

// Send len bytes of payload to dst. The payload starts at
// frame + IP_HEADROOM; the headers are written in front of it.
// src is IP_ADDR_ANY to use the address of the outgoing device.
// Return -1 if there is no route, or the datagram cannot be sent.
int ip_output(uchar protocol, uchar *frame, int len, ip_addr_t src,
              ip_addr_t dst);

#endif
