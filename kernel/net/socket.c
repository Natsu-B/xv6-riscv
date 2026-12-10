//
// sockets: the network endpoints behind socket file descriptors.
//

#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "../socket.h"
#include "net.h"
#include "ip.h"
#include "udp.h"

struct socket {
  int type; // SOCK_*
  struct udp_pcb *udp;
};

struct socket *
socket_alloc(int type)
{
  if (type != SOCK_DGRAM)
    return 0;

  struct socket *s = kmalloc(sizeof(*s));
  if (s == 0)
    return 0;
  s->type = type;
  if ((s->udp = udp_open()) == 0) {
    kmfree(s, sizeof(*s));
    return 0;
  }
  return s;
}

// called by fileclose() when the last descriptor is closed.
void
socket_close(struct socket *s)
{
  udp_close(s->udp);
  kmfree(s, sizeof(*s));
}

int
socket_bind(struct socket *s, ip_addr_t addr, uint16 port)
{
  return udp_bind(s->udp, addr, port);
}

// buf is a user address.
int
socket_sendto(struct socket *s, uint64 buf, int n, ip_addr_t addr, uint16 port)
{
  return udp_sendto(s->udp, 1, buf, n, addr, port);
}

// buf is a user address.
int
socket_recvfrom(struct socket *s, uint64 buf, int n, ip_addr_t *addr,
                uint16 *port)
{
  return udp_recvfrom(s->udp, 1, buf, n, addr, port);
}

// read() takes the next datagram, like recvfrom() without the sender.
int
socket_read(struct socket *s, uint64 buf, int n)
{
  ip_addr_t addr;
  uint16 port;

  return socket_recvfrom(s, buf, n, &addr, &port);
}

// a datagram socket has no peer to write() to; use sendto().
int
socket_write(struct socket *s, uint64 buf, int n)
{
  return -1;
}
