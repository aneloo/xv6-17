
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "elf.h"
#include "defs.h"

#ifndef ASLR_MODE
#define ASLR_MODE 1
#endif
#ifndef ASLR_SEED
#define ASLR_SEED 0
#endif

enum {
  ASLR_MIN,
  ASLR_RANDOM,
  ASLR_MAX,
  ASLR_MAX_BASE,
  ASLR_MAX_STACK,
  ASLR_MAX_HEAP
};
#if ASLR_MODE < 0 || ASLR_MODE > 5
#error "ASLR_MODE must be 0..5"
#endif
static const uchar reach_bits[] = {13, 13, 20};
static const uint floor_pages[] = {256, 16384};
static const uchar pinned_high[] = {
  [ASLR_MIN] = 0,
  [ASLR_RANDOM] = 0,
  [ASLR_MAX] = 1 << ASLR_BASE | 1 << ASLR_STACK | 1 << ASLR_HEAP,
  [ASLR_MAX_BASE] = 1 << ASLR_BASE,
  [ASLR_MAX_STACK] = 1 << ASLR_STACK,
  [ASLR_MAX_HEAP] = 1 << ASLR_HEAP,
};

static uint seq;
static uint64
draw(uint n)
{
  static uint64 seed = ASLR_SEED;
  uint64 s = __atomic_load_n(&seed, __ATOMIC_RELAXED);
  if (!s) {
    uint64 candidate = r_time() | 1, expected = 0;
    __atomic_compare_exchange_n(&seed, &expected, candidate, 0,
                                __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    s = __atomic_load_n(&seed, __ATOMIC_RELAXED);
  }
  uint64 pebble = ASLR_SEED ? 0 : r_time() * 0xd6e8feb86659fd93UL;
  uint64 x =
    s + pebble +
    0x9e3779b97f4a7c15UL * __atomic_add_fetch(&seq, 1, __ATOMIC_RELAXED);
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9UL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebUL;
  return (x ^ (x >> 31)) & (n - 1);
}

static uint64
aslr_pages(int region)
{
  uint max = 1u << reach_bits[region];
  if (ASLR_MODE == ASLR_RANDOM)
    return 1 + draw(max);
  return pinned_high[ASLR_MODE] >> region & 1 ? max : 1;
}

uint64
aslr_place(int region)
{
  uint64 k = aslr_pages(region);
  if (region == ASLR_STACK)
    return TRAPFRAME - k * PGSIZE;
  return (floor_pages[region] + k) * PGSIZE;
}

struct dynamic {
  uint64 tag, val;
};
struct rela {
  uint64 offset, info;
  long addend;
};

static int
fromfile(struct inode *ip, uint64 off, void *out, uint size)
{
  return off <= ip->size && size <= ip->size - off &&
         readi(ip, 0, (uint64)out, off, size) == size;
}

static int
inside(uint64 lo, uint64 size, uint64 addr, uint64 len)
{
  return addr >= lo && addr - lo <= size && len <= size - (addr - lo);
}

static int
aslr_load_fixed(struct inode *ip, pagetable_t pt, struct elfhdr *e, uint64 *end,
                uint64 *entry)
{
  uint64 tide = 0;
  int runnable = 0;
  if (e->magic != ELF_MAGIC || e->elf[0] != 2 || e->elf[1] != 1 ||
      e->machine != 243 || e->phentsize != sizeof(struct proghdr) ||
      !e->phnum || e->phnum > 16 || e->phoff > ip->size)
    return -1;
  *end = 0;
  for (int i = 0; i < e->phnum; i++) {
    struct proghdr h;
    if (!fromfile(ip, e->phoff + i * sizeof(h), &h, sizeof(h)))
      return -1;
    if (h.type == 2 || h.type == 3 || h.type == 7)
      return -1;
    if (h.type != ELF_PROG_LOAD || !h.memsz)
      continue;
    if (h.vaddr % PGSIZE || h.vaddr < tide || h.vaddr >= TRAPFRAME / 2 ||
        h.memsz > 16 * 1024 * 1024 || h.filesz > h.memsz || h.off > ip->size ||
        h.filesz > ip->size - h.off)
      return -1;
    int perm = (h.flags & 1 ? PTE_X : 0) | (h.flags & 2 ? PTE_W : 0);
    if (!uvmalloc(pt, h.vaddr, h.vaddr + h.memsz, perm))
      return -1;
    tide = PGROUNDUP(h.vaddr + h.memsz);
    *end = h.vaddr + h.memsz;
    for (uint64 off = 0; off < h.filesz; off += PGSIZE) {
      uint n = h.filesz - off < PGSIZE ? h.filesz - off : PGSIZE;
      if (!fromfile(ip, h.off + off, (void *)walkaddr(pt, h.vaddr + off), n))
        return -1;
    }
    if ((h.flags & 1) && e->entry >= h.vaddr && e->entry < h.vaddr + h.memsz)
      runnable = 1;
  }
  if (!*end || !runnable)
    return -1;
  *entry = e->entry;
  return 0;
}

int
aslr_load(struct inode *ip, pagetable_t pt, struct elfhdr *e, uint64 *end,
          uint64 *entry)
{
  if (e->type == 2)
    return aslr_load_fixed(ip, pt, e, end, entry);
  struct proghdr seg[2], dyn = {0};
  int count = 0;
  if (e->magic != ELF_MAGIC || e->elf[0] != 2 || e->elf[1] != 1 ||
      e->type != 3 || e->machine != 243 || e->phentsize != sizeof(seg[0]) ||
      (e->phnum < 3 || e->phnum > 4) || e->phoff > ip->size)
    return -1;
  for (int i = 0; i < e->phnum; i++) {
    struct proghdr h;
    if (!fromfile(ip, e->phoff + i * sizeof(h), &h, sizeof(h)))
      return -1;
    if (h.type == 0x70000003)
      continue;
    if (h.type == 2) {
      dyn = h;
      continue;
    }
    if (h.type != ELF_PROG_LOAD || count == 2 ||
        h.flags != (count == 0 ? 5 : 6) || h.align != PGSIZE ||
        (h.off | h.vaddr) % PGSIZE || !h.memsz || h.filesz > h.memsz ||
        h.vaddr >= TRAPFRAME / 2 || h.memsz > 16 * 1024 * 1024 ||
        h.off > ip->size || h.filesz > ip->size - h.off)
      return -1;
    seg[count++] = h;
  }
  if (count != 2 || !dyn.filesz ||
      seg[1].vaddr < PGROUNDUP(seg[0].vaddr + seg[0].memsz) ||
      !inside(seg[0].vaddr, seg[0].filesz, e->entry, 1) ||
      !inside(seg[1].vaddr, seg[1].filesz, dyn.vaddr, dyn.filesz) ||
      dyn.off != seg[1].off + (dyn.vaddr - seg[1].vaddr))
    return -1;
  uint64 base = aslr_place(ASLR_BASE);

  uint64 bias = base - seg[0].vaddr;
  *entry = bias + e->entry;
  for (int i = 0; i < 2; i++) {
    uint64 va = bias + seg[i].vaddr;
    if (!uvmalloc(pt, va, va + seg[i].memsz, i ? PTE_W : PTE_X))
      return -1;
    *end = va + seg[i].memsz;
    for (uint64 off = 0; off < seg[i].filesz; off += PGSIZE) {
      uint n = seg[i].filesz - off < PGSIZE ? seg[i].filesz - off : PGSIZE;
      if (!fromfile(ip, seg[i].off + off, (void *)walkaddr(pt, va + off), n))
        return -1;
    }
  }
  uint64 va = 0, bytes = 0, entsize = 0;
  int terminated = 0;
  for (uint64 off = 0; off + sizeof(struct dynamic) <= dyn.filesz;
       off += sizeof(struct dynamic)) {
    struct dynamic d;
    if (!fromfile(ip, dyn.off + off, &d, sizeof(d)))
      return -1;
    if (!d.tag) {
      terminated = 1;
      break;
    }
    if (d.tag == 7)
      va = d.val;
    if (d.tag == 8)
      bytes = d.val;
    if (d.tag == 9)
      entsize = d.val;
    if (d.tag == 1 || d.tag == 17 || d.tag == 23 || d.tag == 22 || d.tag == 36)
      return -1;
  }
  if (!terminated)
    return -1;
  if (!bytes)
    return 0;
  if (entsize != sizeof(struct rela) || bytes % entsize ||
      !inside(seg[0].vaddr, seg[0].filesz, va, bytes))
    return -1;
  for (uint64 off = 0; off < bytes; off += entsize) {
    struct rela r;
    if (!fromfile(ip, seg[0].off + (va - seg[0].vaddr) + off, &r, sizeof(r)) ||
        r.info != 3 || r.offset % 8 ||
        !inside(seg[1].vaddr, seg[1].memsz, r.offset, 8))
      return -1;
    uint64 dst = bias + r.offset;
    *(uint64 *)(walkaddr(pt, dst) + (dst % PGSIZE)) = bias + (uint64)r.addend;
  }
  return 0;
}
