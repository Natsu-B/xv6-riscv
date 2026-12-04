//
// send an ARP request for QEMU's user-mode network gateway
// and wait for the reply, to test the network driver.
//

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define ETHERTYPE_ARP 0x0806
#define ARP_REQUEST   1
#define ARP_REPLY     2
#define TIMEOUT       100 // ticks
#define NETDEV        1   // eth0

// QEMU slirp defaults.
static uchar my_ip[4] = {10, 0, 2, 15};
static uchar gw_ip[4] = {10, 0, 2, 2};

struct arp_frame {
  uchar dst[6];
  uchar src[6];
  uchar type[2];

  uchar htype[2];
  uchar ptype[2];
  uchar hlen;
  uchar plen;
  uchar oper[2];
  uchar sha[6];
  uchar spa[4];
  uchar tha[6];
  uchar tpa[4];
} __attribute__((packed));

static void
put16(uchar *p, int v)
{
  p[0] = v >> 8;
  p[1] = v;
}

static int
get16(uchar *p)
{
  return (p[0] << 8) | p[1];
}

static void
printmac(uchar *mac)
{
  for (int i = 0; i < 6; i++)
    printf("%s%x%x", i ? ":" : "", mac[i] >> 4, mac[i] & 0xf);
}

int
main(int argc, char *argv[])
{
  uchar mac[6];
  struct arp_frame req;
  uchar buf[1518];

  if (netmac(NETDEV, mac) < 0) {
    printf("arptest: netmac failed\n");
    exit(1);
  }
  printf("arptest: my mac ");
  printmac(mac);
  printf("\n");

  memset(&req, 0, sizeof(req));
  memset(req.dst, 0xff, 6);
  memmove(req.src, mac, 6);
  put16(req.type, ETHERTYPE_ARP);
  put16(req.htype, 1);      // Ethernet
  put16(req.ptype, 0x0800); // IPv4
  req.hlen = 6;
  req.plen = 4;
  put16(req.oper, ARP_REQUEST);
  memmove(req.sha, mac, 6);
  memmove(req.spa, my_ip, 4);
  memmove(req.tpa, gw_ip, 4);

  if (netsend(NETDEV, &req, sizeof(req)) < 0) {
    printf("arptest: netsend failed\n");
    exit(1);
  }

  int start = uptime();
  while (uptime() - start < TIMEOUT) {
    int n = netrecv(NETDEV, buf, sizeof(buf));
    if (n < 0) {
      printf("arptest: netrecv failed\n");
      exit(1);
    }
    if (n == 0) {
      pause(1);
      continue;
    }

    struct arp_frame *rep = (struct arp_frame *)buf;
    if (n < sizeof(*rep) || get16(rep->type) != ETHERTYPE_ARP ||
        get16(rep->oper) != ARP_REPLY || memcmp(rep->spa, gw_ip, 4) != 0)
      continue;

    printf("arptest: 10.0.2.2 is at ");
    printmac(rep->sha);
    printf("\narptest: OK\n");
    exit(0);
  }

  printf("arptest: no reply\n");
  exit(1);
}
