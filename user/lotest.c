//
// test the loopback network device: frames sent on lo
// are received again, in order, unchanged.
//

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define NETDEV_LO 0
#define NFRAME    4
#define RXQ_LEN   16 // NET_RXQ_LEN in kernel/net/net.h

static void
fill(uchar *frame, int len, int seq)
{
  memset(frame, 0, 12); // dst and src MAC
  frame[12] = 0x88;     // local experimental EtherType
  frame[13] = 0xb5;
  for (int i = 14; i < len; i++)
    frame[i] = seq + i;
}

static void
fail(char *msg)
{
  printf("lotest: %s\n", msg);
  exit(1);
}

int
main(int argc, char *argv[])
{
  uchar want[1518], got[1518];
  int lens[NFRAME] = {14, 60, 1000, 1518};

  // nothing queued yet.
  if (netrecv(NETDEV_LO, got, sizeof(got)) != 0)
    fail("queue not empty at start");

  for (int i = 0; i < NFRAME; i++) {
    fill(want, lens[i], i);
    if (netsend(NETDEV_LO, want, lens[i]) < 0)
      fail("netsend failed");
  }

  for (int i = 0; i < NFRAME; i++) {
    fill(want, lens[i], i);
    int n = netrecv(NETDEV_LO, got, sizeof(got));
    if (n != lens[i])
      fail("wrong length");
    if (memcmp(want, got, n) != 0)
      fail("wrong contents");
  }

  if (netrecv(NETDEV_LO, got, sizeof(got)) != 0)
    fail("queue not empty at end");

  // invalid lengths are rejected.
  if (netsend(NETDEV_LO, want, 13) != -1 ||
      netsend(NETDEV_LO, want, 1519) != -1)
    fail("bad length accepted");

  // a frame larger than the buffer stays queued.
  fill(want, 100, 7);
  if (netsend(NETDEV_LO, want, 100) < 0)
    fail("netsend failed");
  if (netrecv(NETDEV_LO, got, 50) != -1)
    fail("short buffer accepted");
  if (netrecv(NETDEV_LO, got, sizeof(got)) != 100 ||
      memcmp(want, got, 100) != 0)
    fail("frame lost after short buffer");

  // a full queue drops further frames.
  for (int i = 0; i < RXQ_LEN; i++) {
    if (netsend(NETDEV_LO, want, 60) < 0)
      fail("netsend failed before queue was full");
  }
  if (netsend(NETDEV_LO, want, 60) != -1)
    fail("frame accepted by full queue");
  for (int i = 0; i < RXQ_LEN; i++) {
    if (netrecv(NETDEV_LO, got, sizeof(got)) != 60)
      fail("frame lost from full queue");
  }

  // bad device index.
  if (netsend(99, want, 60) != -1)
    fail("bad device accepted");

  printf("lotest: OK\n");
  exit(0);
}
