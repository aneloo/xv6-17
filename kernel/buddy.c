#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"
#include "list.h"

static int nsizes;

#define LEAF_SIZE      16
#define MAXSIZE        (nsizes - 1)
#define BLK_SIZE(k)    ((1L << (k)) * LEAF_SIZE)
#define HEAP_SIZE      BLK_SIZE(MAXSIZE)
#define NBLK(k)        (1 << (MAXSIZE - k))
#define ROUNDUP(n, sz) (((((n) - 1) / (sz)) + 1) * (sz))

typedef struct list Bd_list;

struct sz_info {
  Bd_list free;
  char *alloc;
  char *split;
};
typedef struct sz_info Sz_info;

static Sz_info *bd_sizes;
static void *bd_base;
static struct spinlock lock;

int
bit_isset(char *array, int index)
{
  char b = array[index / 8];
  char m = (1 << (index % 8));
  return (b & m) == m;
}

void
bit_set(char *array, int index)
{
  char b = array[index / 8];
  char m = (1 << (index % 8));
  array[index / 8] = (b | m);
}

void
bit_clear(char *array, int index)
{
  char b = array[index / 8];
  char m = (1 << (index % 8));
  array[index / 8] = (b & ~m);
}

void
bd_print_vector(char *vector, int len)
{
  int last, lb;

  last = 1;
  lb = 0;
  for (int b = 0; b < len; b++) {
    if (last == bit_isset(vector, b))
      continue;
    if (last == 1)
      printk(" [%d, %d)", lb, b);
    lb = b;
    last = bit_isset(vector, b);
  }
  if (lb == 0 || last == 1) {
    printk(" [%d, %d)", lb, len);
  }
  printk("\n");
}

void
bd_print()
{
  for (int k = 0; k < nsizes; k++) {
    printk("size %d (blksz %ld nblk %d): free list: ", k, BLK_SIZE(k), NBLK(k));
    lst_print(&bd_sizes[k].free);
    printk("  alloc:");
    bd_print_vector(bd_sizes[k].alloc, NBLK(k));
    if (k > 0) {
      printk("  split:");
      bd_print_vector(bd_sizes[k].split, NBLK(k));
    }
  }
}

int
firstk(uint64 n)
{
  int k = 0;
  uint64 size = LEAF_SIZE;

  while (size < n) {
    k++;
    size *= 2;
  }
  return k;
}

int
blk_index(int k, char *p)
{
  int n = p - (char *)bd_base;
  return n / BLK_SIZE(k);
}

void *
addr(int k, int bi)
{
  int n = bi * BLK_SIZE(k);
  return (char *)bd_base + n;
}

void *
bd_malloc(uint64 nbytes)
{
  int fk, k;

  acquire(&lock);

  fk = firstk(nbytes);
  for (k = fk; k < nsizes; k++) {
    if (!lst_empty(&bd_sizes[k].free))
      break;
  }
  if (k >= nsizes) {
    release(&lock);
    return 0;
  }

  char *p = lst_pop(&bd_sizes[k].free);
  bit_set(bd_sizes[k].alloc, blk_index(k, p));
  for (; k > fk; k--) {

    char *q = p + BLK_SIZE(k - 1);
    bit_set(bd_sizes[k].split, blk_index(k, p));
    bit_set(bd_sizes[k - 1].alloc, blk_index(k - 1, p));
    lst_push(&bd_sizes[k - 1].free, q);
  }
  release(&lock);

  return p;
}

int
size(char *p)
{
  for (int k = 0; k < nsizes; k++) {
    if (bit_isset(bd_sizes[k + 1].split, blk_index(k + 1, p))) {
      return k;
    }
  }
  return 0;
}

void
bd_free(void *p)
{
  void *q;
  int k;

  acquire(&lock);
  for (k = size(p); k < MAXSIZE; k++) {
    int bi = blk_index(k, p);
    int buddy = (bi % 2 == 0) ? bi + 1 : bi - 1;
    bit_clear(bd_sizes[k].alloc, bi);
    if (bit_isset(bd_sizes[k].alloc, buddy)) {
      break;
    }

    q = addr(k, buddy);
    lst_remove(q);
    if (buddy % 2 == 0) {
      p = q;
    }

    bit_clear(bd_sizes[k + 1].split, blk_index(k + 1, p));
  }
  lst_push(&bd_sizes[k].free, p);
  release(&lock);
}

int
blk_index_next(int k, char *p)
{
  int n = (p - (char *)bd_base) / BLK_SIZE(k);
  if ((p - (char *)bd_base) % BLK_SIZE(k) != 0)
    n++;
  return n;
}

int
_log2(uint64 n)
{
  int k = 0;
  while (n > 1) {
    k++;
    n = n >> 1;
  }
  return k;
}

void
bd_mark(void *start, void *stop)
{
  int bi, bj;

  if (((uint64)start % LEAF_SIZE != 0) || ((uint64)stop % LEAF_SIZE != 0))
    panic("bd_mark");

  for (int k = 0; k < nsizes; k++) {
    bi = blk_index(k, start);
    bj = blk_index_next(k, stop);
    for (; bi < bj; bi++) {
      if (k > 0) {

        bit_set(bd_sizes[k].split, bi);
      }
      bit_set(bd_sizes[k].alloc, bi);
    }
  }
}

int
bd_initfree_pair(int k, int bi)
{
  int buddy = (bi % 2 == 0) ? bi + 1 : bi - 1;
  int free = 0;
  if (bit_isset(bd_sizes[k].alloc, bi) != bit_isset(bd_sizes[k].alloc, buddy)) {

    free = BLK_SIZE(k);
    if (bit_isset(bd_sizes[k].alloc, bi))
      lst_push(&bd_sizes[k].free, addr(k, buddy));
    else
      lst_push(&bd_sizes[k].free, addr(k, bi));
  }
  return free;
}

int
bd_initfree(void *bd_left, void *bd_right)
{
  int free = 0;

  for (int k = 0; k < MAXSIZE; k++) {
    int left = blk_index_next(k, bd_left);
    int right = blk_index(k, bd_right);
    free += bd_initfree_pair(k, left);
    if (right <= left)
      continue;
    free += bd_initfree_pair(k, right);
  }
  return free;
}

int
bd_mark_data_structures(char *p)
{
  int meta = p - (char *)bd_base;
  printk("bd: %d meta bytes for managing %ld bytes of memory\n", meta,
         BLK_SIZE(MAXSIZE));
  bd_mark(bd_base, p);
  return meta;
}

int
bd_mark_unavailable(void *end, void *left)
{
  int unavailable = BLK_SIZE(MAXSIZE) - (end - bd_base);
  if (unavailable > 0)
    unavailable = ROUNDUP(unavailable, LEAF_SIZE);
  printk("bd: 0x%x bytes unavailable\n", unavailable);

  void *bd_end = bd_base + BLK_SIZE(MAXSIZE) - unavailable;
  bd_mark(bd_end, bd_base + BLK_SIZE(MAXSIZE));
  return unavailable;
}

void
bd_init(void *base, void *end)
{
  char *p = (char *)ROUNDUP((uint64)base, LEAF_SIZE);
  int sz;

  initlock(&lock, "buddy");
  bd_base = (void *)p;

  nsizes = _log2(((char *)end - p) / LEAF_SIZE) + 1;
  if ((char *)end - p > BLK_SIZE(MAXSIZE)) {
    nsizes++;
  }

  printk("bd: memory sz is %ld bytes; allocate an size array of length %d\n",
         (char *)end - p, nsizes);

  bd_sizes = (Sz_info *)p;
  p += sizeof(Sz_info) * nsizes;
  memset(bd_sizes, 0, sizeof(Sz_info) * nsizes);

  for (int k = 0; k < nsizes; k++) {
    lst_init(&bd_sizes[k].free);
    sz = sizeof(char) * ROUNDUP(NBLK(k), 8) / 8;
    bd_sizes[k].alloc = p;
    memset(bd_sizes[k].alloc, 0, sz);
    p += sz;
  }

  for (int k = 1; k < nsizes; k++) {
    sz = sizeof(char) * (ROUNDUP(NBLK(k), 8)) / 8;
    bd_sizes[k].split = p;
    memset(bd_sizes[k].split, 0, sz);
    p += sz;
  }
  p = (char *)ROUNDUP((uint64)p, LEAF_SIZE);

  int meta = bd_mark_data_structures(p);

  int unavailable = bd_mark_unavailable(end, p);
  void *bd_end = bd_base + BLK_SIZE(MAXSIZE) - unavailable;

  int free = bd_initfree(p, bd_end);

  if (free != BLK_SIZE(MAXSIZE) - meta - unavailable) {
    printk("free %d %ld\n", free, BLK_SIZE(MAXSIZE) - meta - unavailable);
    panic("bd_init: free mem");
  }
}
