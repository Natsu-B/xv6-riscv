#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "net.h"
#include "ether.h"
#include "ip.h"
#include "icmp.h"

#define ICMP_HDR_SIZE 8

#define ICMP_TYPE_ECHOREPLY    0
#define ICMP_TYPE_DEST_UNREACH 3
#define ICMP_TYPE_ECHO         8

// codes of ICMP_TYPE_DEST_UNREACH.
#define ICMP_CODE_NET_UNREACH     0
#define ICMP_CODE_HOST_UNREACH    1
#define ICMP_CODE_PROTO_UNREACH   2
#define ICMP_CODE_PORT_UNREACH    3
#define ICMP_CODE_FRAGMENT_NEEDED 4 // DF set, but the datagram is too large

// the message follows the IP header, 2 bytes past a 4-byte boundary,
// so it is packed like ip_hdr.
struct icmp_hdr {
  uchar type;    // ICMP_TYPE_*
  uchar code;    // ICMP_CODE_*, depending on type
  uint16 sum;    // checksum of the whole message
  uint32 values; // depends on type
} __attribute__((packed));

// ICMP_TYPE_ECHO and ICMP_TYPE_ECHOREPLY. a reply carries the id, seq
// and data of the request.
struct icmp_echo {
  uchar type;
  uchar code; // 0
  uint16 sum;
  uint16 id;  // chosen by the sender to match replies to requests
  uint16 seq; // sequence number
  uchar data[];
} __attribute__((packed));

#define NPING 8 // echo requests waiting for a reply

static const uchar ping_data[] = "xv6 ping";

// echo requests sent by icmp_ping(), waiting for their replies.
static struct spinlock icmp_lock;
static struct ping {
  int used;
  ip_addr_t addr;
  uint16 id;
  uint16 seq;
  int replied;
  uint when; // ticks when the reply came
} pings[NPING];

static uint icmp_id; // id of the next echo request

void
icmp_init(void)
{
  initlock(&icmp_lock, "icmp");
}

// values is the word after the checksum, already in network byte order.
static int
icmp_output(uchar type, uchar code, uint32 values, const uchar *data, int len,
            ip_addr_t src, ip_addr_t dst)
{
  int size = IP_HEADROOM + ICMP_HDR_SIZE + len;
  uchar *frame = kmalloc(size);
  if (frame == 0)
    return -1;

  struct icmp_hdr *hdr = (struct icmp_hdr *)(frame + IP_HEADROOM);
  hdr->type = type;
  hdr->code = code;
  hdr->sum = 0;
  hdr->values = values;
  memmove((uchar *)hdr + ICMP_HDR_SIZE, data, len);
  hdr->sum = hton16(cksum16(hdr, ICMP_HDR_SIZE + len, 0));

  int r = ip_output(IP_PROTOCOL_ICMP, frame, ICMP_HDR_SIZE + len, src, dst);
  kmfree(frame, size);
  return r;
}

static void
icmp_echo_reply(ip_addr_t src, struct icmp_echo *echo)
{
  acquire(&icmp_lock);
  for (int i = 0; i < NPING; i++) {
    struct ping *p = &pings[i];
    if (p->used && !p->replied && p->addr == src && p->id == ntoh16(echo->id) &&
        p->seq == ntoh16(echo->seq)) {
      p->replied = 1;
      p->when = __atomic_load_n(&ticks, __ATOMIC_RELAXED);
    }
  }
  release(&icmp_lock);
}

void
icmp_input(struct ip_iface *iface, ip_addr_t src, ip_addr_t dst, uchar *data,
           int len)
{
  struct icmp_hdr *hdr = (struct icmp_hdr *)data;

  if (len < ICMP_HDR_SIZE)
    return;

  // the checksum covers the whole message.
  if (cksum16(data, len, 0) != 0)
    return;

  switch (hdr->type) {
  case ICMP_TYPE_ECHO:
    // if every host answered a broadcast request, the replies would flood
    // the sender. RFC 1122 3.2.2.6 lets hosts ignore such requests.
    if (dst != iface->addr)
      return;
    icmp_output(ICMP_TYPE_ECHOREPLY, 0, hdr->values, data + ICMP_HDR_SIZE,
                len - ICMP_HDR_SIZE, dst, src);
    break;
  case ICMP_TYPE_ECHOREPLY:
    icmp_echo_reply(src, (struct icmp_echo *)data);
    break;
  default:
    // RFC 1122 3.2.2: messages of unknown type are silently discarded.
    break;
  }
}

// wait until p is replied to, timeout ticks pass since start, or the
// process is killed. the reply does not wake us; we look once per tick.
static int
icmp_wait(struct ping *p, uint start, int timeout)
{
  int rtt = -1;

  acquire(&tickslock);
  for (;;) {
    acquire(&icmp_lock);
    if (p->replied)
      rtt = p->when - start;
    release(&icmp_lock);

    if (rtt >= 0 || ticks - start >= timeout || killed(myproc()))
      break;

    sleep_prepare(&ticks);
    release(&tickslock);
    sleep();
    acquire(&tickslock);
  }
  release(&tickslock);

  return rtt;
}

int
icmp_ping(ip_addr_t dst, int seq, int timeout)
{
  struct ping *p = 0;

  acquire(&icmp_lock);
  for (int i = 0; i < NPING; i++) {
    if (!pings[i].used) {
      p = &pings[i];
      break;
    }
  }
  if (p == 0) {
    release(&icmp_lock);
    return -1;
  }
  p->used = 1;
  p->addr = dst;
  p->id = __atomic_fetch_add(&icmp_id, 1, __ATOMIC_RELAXED);
  p->seq = seq;
  p->replied = 0;
  release(&icmp_lock);

  // struct icmp_echo puts id before seq.
  uint32 values = hton16(p->id) | (uint32)hton16(p->seq) << 16;
  uint start = __atomic_load_n(&ticks, __ATOMIC_RELAXED);
  int rtt = -1;
  if (icmp_output(ICMP_TYPE_ECHO, 0, values, ping_data, sizeof(ping_data),
                  IP_ADDR_ANY, dst) == 0)
    rtt = icmp_wait(p, start, timeout);

  acquire(&icmp_lock);
  p->used = 0;
  release(&icmp_lock);

  return rtt;
}
