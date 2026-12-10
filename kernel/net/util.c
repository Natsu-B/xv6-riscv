//
// helpers shared by the protocols.
//

#include "../types.h"
#include "../riscv.h"
#include "../defs.h"
#include "../spinlock.h"
#include "net.h"

// Internet checksum (RFC 1071) of len bytes at data, continuing from the
// partial sum init (0, or ~cksum16() of a pseudo header). The data is read
// byte by byte, so it need not be aligned. Return the checksum in host
// byte order. Summing data that contains a correct checksum gives 0.
uint16
cksum16(const void *data, int len, uint32 init)
{
  const uchar *p = data;
  uint32 sum = init;

  for (; len > 1; len -= 2, p += 2)
    sum += (p[0] << 8) | p[1];
  if (len > 0)
    sum += p[0] << 8; // pad an odd byte with a zero
  while (sum >> 16)
    sum = (sum & 0xffff) + (sum >> 16);

  return ~sum;
}
