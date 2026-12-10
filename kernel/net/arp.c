//
// ARP (RFC 826): find the MAC address of an IPv4 address on the same
// network, and answer requests for our own addresses.
//

#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "net.h"
#include "ether.h"
#include "ip.h"
#include "arp.h"

#define ARP_HRD_ETHER 1             // hardware type: Ethernet
#define ARP_PRO_IP    ETHER_TYPE_IP // protocol type: IPv4

#define ARP_OP_REQUEST 1
#define ARP_OP_REPLY   2

#define ARP_HDR_SIZE 28

// an ARP message for IPv4 over Ethernet. it follows the Ethernet header,
// so spa and tpa are not 4-byte aligned.
struct arp_hdr {
  uint16 hrd;             // ARP_HRD_ETHER
  uint16 pro;             // ARP_PRO_IP
  uchar hln;              // NET_MAC_LEN
  uchar pln;              // sizeof(ip_addr_t)
  uint16 op;              // ARP_OP_*
  uchar sha[NET_MAC_LEN]; // sender MAC
  ip_addr_t spa;          // sender IP
  uchar tha[NET_MAC_LEN]; // target MAC, zero in a request
  ip_addr_t tpa;          // target IP
} __attribute__((packed));

#define ARP_CACHE_SIZE    16
#define ARP_CACHE_TIMEOUT 300 // ticks (30 seconds) before a MAC is asked again
#define ARP_RETRY         10  // ticks between requests for the same address

#define ARP_FREE       0
#define ARP_INCOMPLETE 1 // request sent, no reply yet
#define ARP_RESOLVED   2

// a cached mapping from an IP address on iface's network to its MAC.
// the same IP address may be on two networks, so iface is part of the key.
struct arp_entry {
  int state; // ARP_*
  struct ip_iface *iface;
  ip_addr_t pa;
  uchar ha[NET_MAC_LEN];
  uint updated; // ticks when the entry was last set
};

// arp_input() runs in the network worker, arp_resolve() in any process
// that sends, so the cache is locked.
static struct spinlock arp_lock;
static struct arp_entry arp_cache[ARP_CACHE_SIZE];

void
arp_init(void)
{
  initlock(&arp_lock, "arp");
}

static uint
arp_now(void)
{
  return __atomic_load_n(&ticks, __ATOMIC_RELAXED);
}

// called with arp_lock held.
static struct arp_entry *
arp_cache_lookup(struct ip_iface *iface, ip_addr_t pa)
{
  for (int i = 0; i < ARP_CACHE_SIZE; i++) {
    struct arp_entry *e = &arp_cache[i];
    if (e->state != ARP_FREE && e->iface == iface && e->pa == pa)
      return e;
  }
  return 0;
}

// return a free entry, or else the one set longest ago.
// called with arp_lock held.
static struct arp_entry *
arp_cache_alloc(struct ip_iface *iface, ip_addr_t pa)
{
  struct arp_entry *oldest = 0;
  uint now = arp_now();

  for (int i = 0; i < ARP_CACHE_SIZE; i++) {
    struct arp_entry *e = &arp_cache[i];
    if (e->state == ARP_FREE) {
      oldest = e;
      break;
    }
    if (oldest == 0 || now - e->updated > now - oldest->updated)
      oldest = e;
  }

  oldest->iface = iface;
  oldest->pa = pa;
  return oldest;
}

// send a request for tpa if tha is 0, else a reply to tha and tpa.
static int
arp_output(struct ip_iface *iface, int op, const uchar *tha, ip_addr_t tpa)
{
  uchar frame[ETHER_HEADER_LEN + ARP_HDR_SIZE];
  struct arp_hdr *msg = (struct arp_hdr *)(frame + ETHER_HEADER_LEN);

  msg->hrd = hton16(ARP_HRD_ETHER);
  msg->pro = hton16(ARP_PRO_IP);
  msg->hln = NET_MAC_LEN;
  msg->pln = sizeof(ip_addr_t);
  msg->op = hton16(op);
  memmove(msg->sha, iface->dev->mac, NET_MAC_LEN);
  msg->spa = iface->addr;
  if (tha)
    memmove(msg->tha, tha, NET_MAC_LEN);
  else
    memset(msg->tha, 0, NET_MAC_LEN);
  msg->tpa = tpa;

  return ether_output(iface->dev, ETHER_TYPE_ARP, tha ? tha : ether_broadcast,
                      frame, ARP_HDR_SIZE);
}

void
arp_input(struct netdev *dev, uchar *data, int len)
{
  struct arp_hdr *msg = (struct arp_hdr *)data;

  // len may include Ethernet padding past the message.
  if (len < ARP_HDR_SIZE)
    return;
  if (ntoh16(msg->hrd) != ARP_HRD_ETHER || ntoh16(msg->pro) != ARP_PRO_IP ||
      msg->hln != NET_MAC_LEN || msg->pln != sizeof(ip_addr_t))
    return;

  struct ip_iface *iface = ip_iface_get(dev);
  if (iface == 0)
    return;

  ip_addr_t spa = msg->spa;
  int for_us = msg->tpa == iface->addr;

  // as RFC 826 says: refresh the sender's entry if we have one, and add
  // one if the message is for us, since we are likely to talk back.
  // a sender without an address yet (spa 0) is not cached.
  if (spa != IP_ADDR_ANY) {
    acquire(&arp_lock);
    struct arp_entry *e = arp_cache_lookup(iface, spa);
    if (e == 0 && for_us)
      e = arp_cache_alloc(iface, spa);
    if (e) {
      e->state = ARP_RESOLVED;
      memmove(e->ha, msg->sha, NET_MAC_LEN);
      e->updated = arp_now();
    }
    release(&arp_lock);
  }

  if (for_us && ntoh16(msg->op) == ARP_OP_REQUEST)
    arp_output(iface, ARP_OP_REPLY, msg->sha, spa);
}

int
arp_resolve(struct ip_iface *iface, ip_addr_t pa, uchar *ha)
{
  int send = 0;
  uint now = arp_now();

  acquire(&arp_lock);
  struct arp_entry *e = arp_cache_lookup(iface, pa);
  if (e && e->state == ARP_RESOLVED && now - e->updated < ARP_CACHE_TIMEOUT) {
    memmove(ha, e->ha, NET_MAC_LEN);
    release(&arp_lock);
    return 0;
  }

  // unknown, expired, or asked for ARP_RETRY ticks ago without a reply.
  if (e == 0 || e->state == ARP_RESOLVED || now - e->updated >= ARP_RETRY) {
    if (e == 0)
      e = arp_cache_alloc(iface, pa);
    e->state = ARP_INCOMPLETE;
    e->updated = now;
    send = 1;
  }
  release(&arp_lock);

  if (send)
    arp_output(iface, ARP_OP_REQUEST, 0, pa);
  return -1;
}
