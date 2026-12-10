//
// send ICMP echo requests and wait for the replies.
// usage: ping addr [count]
//

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define TIMEOUT  10 // ticks to wait for a reply
#define INTERVAL 10 // ticks between requests

int
main(int argc, char *argv[])
{
  uint addr;
  int count = 4, received = 0;

  if (argc < 2 || argc > 3 || parseaddr(argv[1], &addr) < 0) {
    fprintf(2, "usage: ping addr [count]\n");
    exit(1);
  }
  if (argc == 3)
    count = atoi(argv[2]);

  for (int seq = 1; seq <= count; seq++) {
    int start = uptime();
    int rtt = ping(addr, seq, TIMEOUT);
    if (rtt < 0) {
      printf("ping: no reply from %s, seq %d\n", argv[1], seq);
    } else {
      printf("ping: reply from %s, seq %d, %d ticks\n", argv[1], seq, rtt);
      received++;
    }

    // the first request can be lost while the kernel asks for the MAC
    // of the next hop, so keep going instead of sending all at once.
    int left = INTERVAL - (uptime() - start);
    if (seq < count && left > 0)
      pause(left);
  }

  printf("ping: %d of %d replied\n", received, count);
  if (received == 0)
    exit(1);
  printf("ping: OK\n");
  exit(0);
}
