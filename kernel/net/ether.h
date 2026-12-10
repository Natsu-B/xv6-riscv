#ifndef XV6_NET_ETHER_H
#define XV6_NET_ETHER_H

// include after net.h.

#define ETHER_HEADER_LEN  14
#define ETHER_PAYLOAD_MAX 1500

#define ETHER_TYPE_IP   0x0800
#define ETHER_TYPE_ARP  0x0806
#define ETHER_TYPE_IPV6 0x86DD

extern const uchar ether_broadcast[NET_MAC_LEN];

// Called by the network worker with a frame taken from dev.
void ether_input(struct netdev *dev, uchar *frame, int len);

// Send len bytes of payload to dst. The payload starts at
// frame + ETHER_HEADER_LEN; the header is written in front of it.
// Return -1 if the frame cannot be queued.
int ether_output(struct netdev *dev, uint16 type, const uchar *dst,
                 uchar *frame, int len);

#endif
