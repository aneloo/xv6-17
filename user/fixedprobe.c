#include "kernel/types.h"
#include "user/user.h"

static int marker = 17;
static volatile int zeroes[1025];
static int *volatile pointer = &marker;
static int
plus(int a)
{
  return a + 1;
}
static int (*volatile func)(int) = plus;
extern char end[];

int
main(void)
{
  int local;
  if (pointer != &marker || *pointer != 17 || func(41) != 42 || zeroes[0] ||
      zeroes[1024])
    exit(1);

  printf("FIXED %p %p %p %p %p\n", (void *)plus, (void *)&marker, (void *)end,
         (void *)&local, (void *)sbrk(0));
  return 0;
}
