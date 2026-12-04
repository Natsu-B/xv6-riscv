#ifndef XV6_NET_H
#define XV6_NET_H

#define NET_MAC_LEN 6
#define NET_FRAME_MAX 1518

void virtio_net_mac(unsigned char mac[NET_MAC_LEN]);

// Copy an Ethernet frame to the transmit queue. Return -1 if it cannot be queued.
// The frame is a user address if user_src is 1, a kernel address otherwise.
int virtio_net_send(int user_src, uint64 src, int len);

// Return the frame length, 0 if none is ready, or -1 if capacity is too small
// or the copy fails. A frame that is not copied stays queued for a later call.
// dst is a user address if user_dst is 1, a kernel address otherwise.
int virtio_net_recv(int user_dst, uint64 dst, int capacity);

#endif
