// POCA Copyright (c) 2026, The Regents of The University of Colorado
/* For tests/poky/lock.cpp and app.cpp only: loaded into a test process, it
 * makes flock() fail as on a volume without locks (POCA_TEST_NOFLOCK set), or
 * makes every folder look like a network volume (POCA_TEST_NETWORK set). */
#define _GNU_SOURCE /* RTLD_NEXT */
#include <errno.h>
#include <stdlib.h>
#include <sys/file.h>
#ifdef __APPLE__
#include <sys/param.h>
#include <sys/mount.h>
#else
#include <dlfcn.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <unistd.h>
#endif

#ifdef __APPLE__
static int test_flock(int fd, int op)
{
  if (getenv("POCA_TEST_NOFLOCK")) { errno = ENOTSUP; return -1; }
  return flock(fd, op);
}
static int test_statfs(const char *path, struct statfs *s)
{
  int result = statfs(path, s);
  if (result == 0 && getenv("POCA_TEST_NETWORK")) s->f_flags &= ~MNT_LOCAL;
  return result;
}
#define INTERPOSE(with, what) \
  __attribute__((used, section("__DATA,__interpose"))) \
  static struct { const void *a, *b; } interpose_##what = { (const void *)with, (const void *)what };
INTERPOSE(test_flock, flock)
INTERPOSE(test_statfs, statfs)
#else
int flock(int fd, int op)
{
  if (getenv("POCA_TEST_NOFLOCK")) { errno = ENOTSUP; return -1; }
  return (int)syscall(SYS_flock, fd, op);
}
int statfs(const char *path, struct statfs *s)
{
  int (*real)(const char *, struct statfs *) =
    (int (*)(const char *, struct statfs *))dlsym(RTLD_NEXT, "statfs");
  int result = real(path, s);
  if (result == 0 && getenv("POCA_TEST_NETWORK")) s->f_type = 0x6969; /* NFS */
  return result;
}
#endif
