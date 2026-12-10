//
// network system calls.
//
// netsend(), netrecv() and netmac() handle raw Ethernet frames, for
// debugging network devices. their first argument is the device index:
// 0 is lo, 1 is eth0. netrecv() reads copies of the frames the network
// worker received.
//
// IPv4 addresses are in network byte order, ports in host byte order.
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "net/net.h"
#include "net/ether.h"
#include "net/ip.h"
#include "net/icmp.h"

static struct netdev *
argnetdev(int n)
{
  int index;

  argint(n, &index);
  return netdev_get(index);
}

uint64
sys_netsend(void)
{
  struct netdev *dev;
  uint64 frame;
  int len;

  if ((dev = argnetdev(0)) == 0)
    return -1;
  argaddr(1, &frame);
  argint(2, &len);

  return netdev_send(dev, 1, frame, len);
}

uint64
sys_netrecv(void)
{
  struct netdev *dev;
  uint64 frame;
  int capacity;

  if ((dev = argnetdev(0)) == 0)
    return -1;
  argaddr(1, &frame);
  argint(2, &capacity);

  return netdev_tap_recv(dev, 1, frame, capacity);
}

uint64
sys_netmac(void)
{
  struct netdev *dev;
  uint64 dst;

  if ((dev = argnetdev(0)) == 0)
    return -1;
  argaddr(1, &dst);

  if (either_copyout(1, dst, dev->mac, sizeof(dev->mac)) < 0)
    return -1;
  return 0;
}

// ping(addr, seq, timeout): send an ICMP echo request to addr, an IPv4
// address in network byte order, and wait up to timeout ticks.
// return the round-trip time in ticks, or -1.
uint64
sys_ping(void)
{
  int addr, seq, timeout;

  argint(0, &addr);
  argint(1, &seq);
  argint(2, &timeout);

  return icmp_ping((ip_addr_t)addr, seq, timeout);
}

// fetch the nth argument as a socket file descriptor.
static struct socket *
argsock(int n)
{
  struct file *f;

  if (argfd(n, 0, &f) < 0 || f->type != FD_SOCK)
    return 0;
  return f->sock;
}

// fetch the nth argument as a port number.
static int
argport(int n, uint16 *port)
{
  int p;

  argint(n, &p);
  if (p < 0 || p > 0xffff)
    return -1;
  *port = p;
  return 0;
}

// socket(type): return a file descriptor for a new socket.
uint64
sys_socket(void)
{
  int type, fd;
  struct socket *s;
  struct file *f;

  argint(0, &type);
  if ((s = socket_alloc(type)) == 0)
    return -1;
  if ((f = filealloc()) == 0) {
    socket_close(s);
    return -1;
  }
  if ((fd = fdalloc(f)) < 0) {
    fileclose(f); // FD_NONE, so the socket is not closed with it
    socket_close(s);
    return -1;
  }
  f->type = FD_SOCK;
  f->readable = 1;
  f->writable = 1;
  f->sock = s;
  return fd;
}

// bind(fd, addr, port): receive datagrams sent to addr:port.
// addr 0 means any local address, port 0 any free port.
uint64
sys_bind(void)
{
  struct socket *s;
  int addr;
  uint16 port;

  if ((s = argsock(0)) == 0)
    return -1;
  argint(1, &addr);
  if (argport(2, &port) < 0)
    return -1;
  return socket_bind(s, (ip_addr_t)addr, port);
}

// sendto(fd, buf, n, addr, port): send n bytes as one datagram.
uint64
sys_sendto(void)
{
  struct socket *s;
  uint64 buf;
  int n, addr;
  uint16 port;

  if ((s = argsock(0)) == 0)
    return -1;
  argaddr(1, &buf);
  argint(2, &n);
  argint(3, &addr);
  if (argport(4, &port) < 0)
    return -1;
  return socket_sendto(s, buf, n, (ip_addr_t)addr, port);
}

// recvfrom(fd, buf, n, addrp, portp): wait for a datagram and copy up to
// n bytes of it to buf. its sender is stored in *addrp and *portp unless
// they are 0.
uint64
sys_recvfrom(void)
{
  struct socket *s;
  uint64 buf, addrp, portp;
  int n;
  ip_addr_t addr;
  uint16 port;

  if ((s = argsock(0)) == 0)
    return -1;
  argaddr(1, &buf);
  argint(2, &n);
  argaddr(3, &addrp);
  argaddr(4, &portp);

  int r = socket_recvfrom(s, buf, n, &addr, &port);
  if (r < 0)
    return -1;

  int p = port;
  if ((addrp && either_copyout(1, addrp, &addr, sizeof(addr)) < 0) ||
      (portp && either_copyout(1, portp, &p, sizeof(p)) < 0))
    return -1;
  return r;
}
