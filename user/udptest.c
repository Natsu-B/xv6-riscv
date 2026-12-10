//
// test UDP sockets on lo: datagrams reach the bound port, and replies
// come back to the port the sender was given.
//

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/socket.h"
#include "user/user.h"

#define PORT          7777
#define EPHEMERAL_MIN 49152 // UDP_EPHEMERAL_MIN in kernel/net/udp.c

static uint lo;

static void
fail(char *msg)
{
  printf("udptest: %s\n", msg);
  exit(1);
}

// receive a datagram on fd and check it.
static void
expect(int fd, char *want, int n, int from_port)
{
  char buf[64];
  uint addr;
  int port;

  if (recvfrom(fd, buf, sizeof(buf), &addr, &port) != n ||
      memcmp(buf, want, n) != 0)
    fail("wrong datagram");
  if (addr != lo || (from_port && port != from_port))
    fail("wrong sender");
}

int
main(int argc, char *argv[])
{
  char buf[64];
  uint addr;
  int port;

  parseaddr("127.0.0.1", &lo);

  if (socket(99) != -1)
    fail("bad socket type accepted");
  int a = socket(SOCK_DGRAM), b = socket(SOCK_DGRAM);
  if (a < 0 || b < 0)
    fail("socket failed");
  if (bind(a, 0, PORT) < 0)
    fail("bind failed");
  if (bind(b, 0, PORT) != -1)
    fail("port bound twice");
  if (bind(0, 0, PORT + 1) != -1)
    fail("bind on the console accepted");

  // b is bound to a free port by its first sendto().
  if (sendto(b, "hello", 5, lo, PORT) != 5)
    fail("sendto failed");
  if (recvfrom(a, buf, sizeof(buf), &addr, &port) != 5 ||
      memcmp(buf, "hello", 5) != 0)
    fail("wrong datagram");
  if (addr != lo || port < EPHEMERAL_MIN)
    fail("wrong sender");

  // the reply goes back to that port.
  if (sendto(a, "world", 5, addr, port) != 5)
    fail("reply failed");
  expect(b, "world", 5, PORT);

  // read() takes a datagram without its sender; write() has no peer.
  sendto(b, "again", 5, lo, PORT);
  if (read(a, buf, sizeof(buf)) != 5 || memcmp(buf, "again", 5) != 0)
    fail("read failed");
  if (write(a, "x", 1) != -1)
    fail("write without a peer accepted");

  // a datagram is never split: what does not fit is discarded.
  sendto(b, "0123456789", 10, lo, PORT);
  sendto(b, "z", 1, lo, PORT);
  if (recvfrom(a, buf, 4, 0, 0) != 4 || memcmp(buf, "0123", 4) != 0)
    fail("short read failed");
  expect(a, "z", 1, 0);

  // a child shares the socket, and echoes one datagram.
  int pid = fork();
  if (pid < 0)
    fail("fork failed");
  if (pid == 0) {
    int n = recvfrom(a, buf, sizeof(buf), &addr, &port);
    sendto(a, buf, n, addr, port);
    exit(0);
  }
  sendto(b, "fork", 4, lo, PORT);
  expect(b, "fork", 4, PORT);
  wait(0);

  // the port is free again once every descriptor is closed.
  close(a);
  int c = socket(SOCK_DGRAM);
  if (bind(c, 0, PORT) < 0)
    fail("port not freed by close");
  close(b);
  close(c);

  printf("udptest: OK\n");
  exit(0);
}
