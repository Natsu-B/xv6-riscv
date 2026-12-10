//
// UDP (RFC 768): datagrams between ports.
//

#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "net.h"
#include "ether.h"
#include "ip.h"
#include "udp.h"

#define UDP_HDR_SIZE    8
#define UDP_HEADROOM    (IP_HEADROOM + UDP_HDR_SIZE)
#define UDP_PAYLOAD_MAX (ETHER_PAYLOAD_MAX - IP_HDR_SIZE_MIN - UDP_HDR_SIZE)

#define NUDP        16 // PCBs
#define UDP_RXQ_LEN 16 // datagrams queued per PCB

// ports picked by udp_bind() when asked for port 0.
#define UDP_EPHEMERAL_MIN 49152
#define UDP_EPHEMERAL_MAX 65535

// the header follows the IP header, 2 bytes past a 4-byte boundary.
struct udp_hdr {
  uint16 sport;
  uint16 dport;
  uint16 len; // header and data
  uint16 sum; // 0 if the sender did not compute it
} __attribute__((packed));

// the checksum also covers these fields of the IP header.
struct udp_pseudo_hdr {
  ip_addr_t src;
  ip_addr_t dst;
  uchar zero;
  uchar protocol;
  uint16 len;
} __attribute__((packed));

// a datagram waiting in a PCB.
struct udp_dgram {
  struct udp_dgram *next;
  ip_addr_t addr; // sender
  uint16 port;
  int len;
  uchar data[];
};

struct udp_pcb {
  int used;
  ip_addr_t addr; // local address, or IP_ADDR_ANY
  uint16 port;    // local port, 0 if not bound

  struct udp_dgram *head; // oldest
  struct udp_dgram *tail;
  int count;
  uint64 dropped; // datagrams that did not fit
};

// udp_input() runs in the network worker, the rest in processes.
static struct spinlock udp_lock;
static struct udp_pcb udp_pcbs[NUDP];
static uint16 udp_next_port = UDP_EPHEMERAL_MIN;

void
udp_init(void)
{
  initlock(&udp_lock, "udp");
}

// checksum of the pseudo header, the UDP header and the data.
static uint16
udp_cksum(ip_addr_t src, ip_addr_t dst, uchar *udp, int len)
{
  struct udp_pseudo_hdr pseudo;

  pseudo.src = src;
  pseudo.dst = dst;
  pseudo.zero = 0;
  pseudo.protocol = IP_PROTOCOL_UDP;
  pseudo.len = hton16(len);

  uint16 sum = ~cksum16(&pseudo, sizeof(pseudo), 0);
  return cksum16(udp, len, sum);
}

// return the PCB that receives datagrams sent to addr:port.
// called with udp_lock held.
static struct udp_pcb *
udp_lookup(ip_addr_t addr, uint16 port)
{
  for (int i = 0; i < NUDP; i++) {
    struct udp_pcb *pcb = &udp_pcbs[i];
    if (pcb->used && pcb->port == port &&
        (pcb->addr == IP_ADDR_ANY || pcb->addr == addr))
      return pcb;
  }
  return 0;
}

// is port bound to addr, or to every address?
// called with udp_lock held.
static int
udp_port_used(ip_addr_t addr, uint16 port)
{
  for (int i = 0; i < NUDP; i++) {
    struct udp_pcb *pcb = &udp_pcbs[i];
    if (pcb->used && pcb->port == port &&
        (pcb->addr == IP_ADDR_ANY || addr == IP_ADDR_ANY || pcb->addr == addr))
      return 1;
  }
  return 0;
}

int
udp_input(ip_addr_t src, ip_addr_t dst, uchar *data, int len)
{
  struct udp_hdr *hdr = (struct udp_hdr *)data;

  // a malformed datagram is dropped, not reported.
  if (len < UDP_HDR_SIZE)
    return 0;
  int ulen = ntoh16(hdr->len);
  if (ulen < UDP_HDR_SIZE || ulen > len)
    return 0;
  if (hdr->sum != 0 && udp_cksum(src, dst, data, ulen) != 0)
    return 0;

  int n = ulen - UDP_HDR_SIZE;
  int size = sizeof(struct udp_dgram) + n;
  struct udp_dgram *d = kmalloc(size);
  if (d == 0)
    return 0;
  d->next = 0;
  d->addr = src;
  d->port = ntoh16(hdr->sport);
  d->len = n;
  memmove(d->data, data + UDP_HDR_SIZE, n);

  acquire(&udp_lock);
  struct udp_pcb *pcb = udp_lookup(dst, ntoh16(hdr->dport));
  if (pcb == 0 || pcb->count == UDP_RXQ_LEN) {
    if (pcb)
      pcb->dropped++;
    release(&udp_lock);
    kmfree(d, size);
    return pcb ? 0 : -1;
  }
  if (pcb->tail)
    pcb->tail->next = d;
  else
    pcb->head = d;
  pcb->tail = d;
  pcb->count++;
  release(&udp_lock);

  wakeup(pcb);
  return 0;
}

struct udp_pcb *
udp_open(void)
{
  acquire(&udp_lock);
  for (int i = 0; i < NUDP; i++) {
    struct udp_pcb *pcb = &udp_pcbs[i];
    if (!pcb->used) {
      pcb->used = 1;
      pcb->addr = IP_ADDR_ANY;
      pcb->port = 0;
      pcb->head = pcb->tail = 0;
      pcb->count = 0;
      pcb->dropped = 0;
      release(&udp_lock);
      return pcb;
    }
  }
  release(&udp_lock);
  return 0;
}

// called with udp_lock held.
static int
udp_bind_locked(struct udp_pcb *pcb, ip_addr_t addr, uint16 port)
{
  if (pcb->port != 0)
    return -1;

  if (port == 0) {
    int n = UDP_EPHEMERAL_MAX - UDP_EPHEMERAL_MIN + 1;
    for (; n > 0; n--) {
      port = udp_next_port;
      udp_next_port = port == UDP_EPHEMERAL_MAX ? UDP_EPHEMERAL_MIN : port + 1;
      if (!udp_port_used(addr, port))
        break;
    }
    if (n == 0)
      return -1;
  } else if (udp_port_used(addr, port)) {
    return -1;
  }

  pcb->addr = addr;
  pcb->port = port;
  return 0;
}

int
udp_bind(struct udp_pcb *pcb, ip_addr_t addr, uint16 port)
{
  acquire(&udp_lock);
  int r = udp_bind_locked(pcb, addr, port);
  release(&udp_lock);
  return r;
}

int
udp_sendto(struct udp_pcb *pcb, int user_src, uint64 src, int len,
           ip_addr_t dst, uint16 port)
{
  if (len < 0 || len > UDP_PAYLOAD_MAX || port == 0)
    return -1;

  acquire(&udp_lock);
  if (pcb->port == 0 && udp_bind_locked(pcb, IP_ADDR_ANY, 0) < 0) {
    release(&udp_lock);
    return -1;
  }
  ip_addr_t laddr = pcb->addr;
  uint16 lport = pcb->port;
  release(&udp_lock);

  // the checksum covers the source address, so pick it now.
  if (laddr == IP_ADDR_ANY && (laddr = ip_route_src(dst)) == IP_ADDR_ANY)
    return -1;

  int size = UDP_HEADROOM + len;
  uchar *frame = kmalloc(size);
  if (frame == 0)
    return -1;
  if (either_copyin(frame + UDP_HEADROOM, user_src, src, len) < 0) {
    kmfree(frame, size);
    return -1;
  }

  struct udp_hdr *hdr = (struct udp_hdr *)(frame + IP_HEADROOM);
  hdr->sport = hton16(lport);
  hdr->dport = hton16(port);
  hdr->len = hton16(UDP_HDR_SIZE + len);
  hdr->sum = 0;
  uint16 sum = udp_cksum(laddr, dst, (uchar *)hdr, UDP_HDR_SIZE + len);
  hdr->sum = hton16(sum ? sum : 0xffff); // 0 would mean "no checksum"

  int r = ip_output(IP_PROTOCOL_UDP, frame, UDP_HDR_SIZE + len, laddr, dst);
  kmfree(frame, size);
  return r < 0 ? -1 : len;
}

int
udp_recvfrom(struct udp_pcb *pcb, int user_dst, uint64 dst, int len,
             ip_addr_t *src, uint16 *port)
{
  acquire(&udp_lock);
  while (pcb->head == 0) {
    if (killed(myproc())) {
      release(&udp_lock);
      return -1;
    }
    sleep_prepare(pcb);
    release(&udp_lock);
    sleep();
    acquire(&udp_lock);
  }
  struct udp_dgram *d = pcb->head;
  pcb->head = d->next;
  if (pcb->head == 0)
    pcb->tail = 0;
  pcb->count--;
  release(&udp_lock);

  int n = len < d->len ? len : d->len;
  int r = either_copyout(user_dst, dst, d->data, n);
  *src = d->addr;
  *port = d->port;
  kmfree(d, sizeof(struct udp_dgram) + d->len);
  return r < 0 ? -1 : n;
}

void
udp_close(struct udp_pcb *pcb)
{
  acquire(&udp_lock);
  struct udp_dgram *d = pcb->head;
  pcb->used = 0;
  pcb->head = pcb->tail = 0;
  pcb->count = 0;
  release(&udp_lock);

  while (d) {
    struct udp_dgram *next = d->next;
    kmfree(d, sizeof(struct udp_dgram) + d->len);
    d = next;
  }
}
