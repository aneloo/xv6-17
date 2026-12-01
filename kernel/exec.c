#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "elf.h"

int
kexec(char *path, char **argv)
{
  char *s, *last;
  uint64 entry;
  uint64 argc, sz = 0, sp, ustack[MAXARG], stackbase;
  struct elfhdr elf;
  struct inode *ip;

  pagetable_t pagetable = 0, oldpagetable;
  struct proc *p = myproc();

  begin_op();

  if ((ip = namei(path)) == 0) {
    end_op();
    return -1;
  }
  ilock(ip);

  if (readi(ip, 0, (uint64)&elf, 0, sizeof(elf)) != sizeof(elf))
    goto bad;

  if (elf.magic != ELF_MAGIC)
    goto bad;

  if ((pagetable = proc_pagetable(p)) == 0)
    goto bad;

  if (aslr_load(ip, pagetable, &elf, &sz, &entry) < 0)
    goto bad;
  iunlockput(ip);
  end_op();
  ip = 0;

  p = myproc();
  uint64 oldsz = p->sz;

  uint64 heap_page = aslr_place(ASLR_HEAP);
  uint64 initial_brk = heap_page + PGSIZE;
  uint64 stack_top = aslr_place(ASLR_STACK);
  uint64 guard = stack_top - (USERSTACK + 1) * PGSIZE;
  if (heap_page < PGROUNDUP(sz))
    goto bad;
  if (!uvmalloc(pagetable, guard, stack_top, PTE_W))
    goto bad;
  uvmclear(pagetable, guard);
  sp = stack_top;
  stackbase = sp - USERSTACK * PGSIZE;

  for (argc = 0; argv[argc]; argc++) {
    sp -= strlen(argv[argc]) + 1;
    sp -= sp % 16;
    if (sp < stackbase)
      goto bad;
    if (copyout(pagetable, stack_top, sp, argv[argc], strlen(argv[argc]) + 1) <
        0)
      goto bad;
    ustack[argc] = sp;
  }
  ustack[argc] = 0;

  sp -= (argc + 1) * sizeof(uint64);
  sp -= sp % 16;
  if (sp < stackbase)
    goto bad;
  if (copyout(pagetable, stack_top, sp, (char *)ustack,
              (argc + 1) * sizeof(uint64)) < 0)
    goto bad;

  if (!uvmalloc(pagetable, heap_page, initial_brk, PTE_W))
    goto bad;

  p->trapframe->a1 = sp;

  for (last = s = path; *s; s++)
    if (*s == '/')
      last = s + 1;
  safestrcpy(p->name, last, sizeof(p->name));

  oldpagetable = p->pagetable;
  p->pagetable = pagetable;
  p->heap_base = initial_brk;
  p->stack_floor = guard;
  p->sz = p->heap_base;
  p->trapframe->epc = entry;
  p->trapframe->sp = sp;
  proc_freepagetable(oldpagetable, oldsz);

  return argc;

bad:
  if (pagetable)
    proc_freepagetable(pagetable, sz);
  if (ip) {
    iunlockput(ip);
    end_op();
  }
  return -1;
}
