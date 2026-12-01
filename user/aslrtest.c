#include "kernel/types.h"
#include "user/user.h"

#define PAGE 4096

static char large[3001];

static void
check(int ok, const char *where)
{
  if (!ok) {
    fprintf(2, "Ошибка ASLR %s\n", where);
    exit(1);
  }
}

static void
collect(int pid, int status)
{
  int got;
  check(pid > 0 && wait(&got) == pid && got == status, "статус потомка");
}

static void
run(char *name)
{
  int pid = fork();
  if (pid == 0) {
    char *args[] = {"probe", 0};
    exec(name, args);
    exit(2);
  }
  collect(pid, 0);
}

static int
available(void)
{
  int pages = 0;
  while (sbrk(PAGE) != SBRK_ERROR)
    pages++;
  check(sbrk(-pages * PAGE) != SBRK_ERROR, "освобождение страниц");
  return pages;
}

int
main(int argc, char **argv)
{
  int n = argc == 2 ? atoi(argv[1]) : 16;
  check(n >= 1 && n <= 4096, "число запусков");
  char *base = sbrk(0);
  check(sbrk(-1) == SBRK_ERROR && sbrk(0) == base, "нижняя граница кучи");
  check(sbrklazy(2 * PAGE) == base, "ленивый рост кучи");
  base[0] = 42;
  int fds[2];
  check(pipe(fds) == 0, "создание канала");
  check(write(fds[1], "x", 1) == 1 && read(fds[0], base + PAGE, 1) == 1 &&
          base[PAGE] == 'x',
        "запись в ленивую страницу");
  check(write(fds[1], base - 2 * PAGE, 1) == -1, "чтение за пределами кучи");
  close(fds[0]);
  close(fds[1]);
  int pid = fork();
  if (!pid) {
    check(base[0] == 42 && sbrk(0) == base + 2 * PAGE, "наследование памяти");
    base[0] = 9;
    exit(0);
  }
  collect(pid, 0);
  check(base[0] == 42, "изоляция памяти");
  check(sbrk(-1) != SBRK_ERROR && base[PAGE] == 'x',
        "частичное сокращение кучи");
  check(sbrk(-(2 * PAGE - 1)) != SBRK_ERROR && sbrk(0) == base,
        "сокращение до начала кучи");
  pid = fork();
  if (!pid) {
    *(volatile char *)base = 3;
    exit(1);
  }
  collect(pid, -1);
  for (int i = 0; i < 3; i++) {
    pid = fork();
    if (!pid) {
      volatile uint64 addr = 0;
      if (i == 1)
        addr = (uint64)base - 2 * PAGE;
      else if (i == 2)
        addr = (uint64)main;
      *(volatile char *)addr = 1;
      exit(1);
    }
    collect(pid, -1);
  }
  memset(large, 'a', sizeof(large) - 1);
  char *bad[] = {"probe", large, large, 0};
  (void)available();
  int before = available();
  for (int i = 0; i < 16; i++)
    check(exec("aslrprobe", bad) == -1, "откат exec");
  check(available() == before, "потеря страниц после exec");
  for (int i = 0; i < 4; i++) {
    int child = fork();
    check(child >= 0, "создание потомков");
    if (!child) {
      char *args[] = {"echo", 0};
      exec("echo", args);
      exit(1);
    }
  }
  for (int i = 0; i < 4; i++) {
    int status;
    check(wait(&status) > 0 && status == 0, "запуск программ");
  }
  run("probehi");
  run("fixedprobe");
  run("fixedprobe");
  printf("SERIES\n");
  for (int i = 0; i < n; i++)
    run("aslrprobe");
  printf("Проверки ASLR пройдены\n");
  return 0;
}
