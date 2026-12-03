// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates power-of-two blocks.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

#define MIN_ORDER 3
#define MAX_ORDER 32

static uint64
nextpow2(uint64 x)
{
  x--;
  x |= x >> 1;
  x |= x >> 2;
  x |= x >> 4;
  x |= x >> 8;
  x |= x >> 16;
  return x + 1;
}

static uint64
prevpow2(uint64 x)
{
  x |= x >> 1;
  x |= x >> 2;
  x |= x >> 4;
  x |= x >> 8;
  x |= x >> 16;
  x |= x >> 32;
  return x - (x >> 1);
}

static int
size2order(uint64 size)
{
  int order = 0;

  while (size > 1) {
    size >>= 1;
    order++;
  }

  return order;
}

static int
order2idx(int order)
{
  return order - MIN_ORDER;
}

static uint64
idx2size(int idx)
{
  return 1ULL << (idx + MIN_ORDER);
}

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist[MAX_ORDER - MIN_ORDER + 1];
} kmem;

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  freerange(end, (void *)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  uint64 p;
  uint64 end;
  uint64 align;
  uint64 size;
  int idx;
  struct run *r;

  p = PGROUNDUP((uint64)pa_start);
  end = PGROUNDDOWN((uint64)pa_end);

  while (p < end) {
    align = p & -p;
    size = prevpow2(end - p);

    // Restrict block size by alignment.
    if (p != 0 && size > align)
      size = align;

    // Restrict block size by maximum order.
    if (size > (1ULL << MAX_ORDER))
      size = 1ULL << MAX_ORDER;

    idx = order2idx(size2order(size));

    // Insert block into its free list.
    r = (struct run *)p;
    r->next = kmem.freelist[idx];
    kmem.freelist[idx] = r;

    p += size;
  }
}

static uint64
calc_alloc_size(int size)
{
  if (size < (int)sizeof(struct run))
    return sizeof(struct run);

  return nextpow2(size);
}

// Allocate physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kmalloc(int size)
{
  struct run *r;
  int idx, t;
  uint64 alloc_size;

  if (size < 0)
    return 0;
  alloc_size = calc_alloc_size(size);
  idx = order2idx(size2order(alloc_size));
  t = idx;

  acquire(&kmem.lock);
  r = kmem.freelist[idx];
  while (!r && t < order2idx(MAX_ORDER))
    r = kmem.freelist[++t];
  if (r) {
    kmem.freelist[t] = r->next;
    while (--t >= idx) {
      kmem.freelist[t] = (struct run *)((char *)r + idx2size(t));
      kmem.freelist[t]->next = 0;
    }
  }
  release(&kmem.lock);
  if (r)
    memset((char *)r, 5, alloc_size);

  return (void *)r;
}

static void
search_and_merge_buddy(void *pa, uint64 size)
{
  struct run **link;
  struct run *buddy;
  int idx;

  idx = order2idx(size2order(size));
  if (idx < order2idx(MAX_ORDER)) {
    buddy = (struct run *)((uint64)pa ^ size);
    link = &kmem.freelist[idx];
    while (*link && *link != buddy)
      link = &(*link)->next;
    if (*link) {
      *link = buddy->next;
      search_and_merge_buddy((void *)((uint64)pa & (uint64)buddy), size << 1);
      return;
    }
  }
  ((struct run *)pa)->next = kmem.freelist[idx];
  kmem.freelist[idx] = pa;
}

void
kmfree(void *pa, int size)
{
  uint64 alloc_size = calc_alloc_size(size);
  uint64 addr = (uint64)pa;

  if (size < 0 || addr % alloc_size || addr < PGROUNDUP((uint64)end) ||
      addr >= PHYSTOP || alloc_size > PHYSTOP - addr)
    panic("kmfree");

  memset(pa, 1, alloc_size);
  acquire(&kmem.lock);
  search_and_merge_buddy(pa, alloc_size);
  release(&kmem.lock);
}

void
kfree(void *pa)
{
  kmfree(pa, PGSIZE);
}

void *
kalloc(void)
{
  return kmalloc(PGSIZE);
}
