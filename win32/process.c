/* Unix process, time and password functions for Windows, see
   include/win32/compat.h; signals.c and spawn.c have more of them.

   Not implemented, so these say so and fail:

     fork, execl, execlp, execv    use win32_spawn() instead
     setpgrp
     crypt                         checking and setting passwords
*/
#include "internal.h"

void win32_unsupported(const char *name)
{
  fprintf(stderr, "%s: not implemented on Windows yet\n", name);
  fflush(stderr);
  errno = ENOSYS;
}

/* ---- processes */

pid_t fork(void)
{
  win32_unsupported("fork");
  return -1;
}

int win32_exec(const char *path)
{
  char text[300];

  snprintf(text, sizeof(text), "exec of %s", path);
  win32_unsupported(text);
  return -1;
}

int setpgrp()
{
  win32_unsupported("setpgrp");
  return -1;
}

/* used only to give shared memory an owner, which shmctl() ignores */
uid_t geteuid(void)
{
  return 0;
}

int nice(int increment)
{
  if (increment <= 0) return 0;
  if (SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS))
    return 0;
  win32_set_errno();
  return -1;
}

/* ---- time */

int gettimeofday(struct timeval *tv, void *timezone)
{
  FILETIME now;
  unsigned long long t;

  (void) timezone;
  GetSystemTimePreciseAsFileTime(&now);
  /* in units of 100 nanoseconds, since 1601 */
  t = ((unsigned long long) now.dwHighDateTime << 32 | now.dwLowDateTime)
    - 116444736000000000ULL;
  tv->tv_sec = (long) (t / 10000000);
  tv->tv_usec = (long) (t % 10000000 / 10);
  return 0;
}

/* ---- random numbers, from 0 to 2^31 - 1 as on Unix */

static unsigned long long random_state = 1;

void srandom(unsigned int seed)
{
  random_state = seed;
}

long random(void)
{
  random_state = random_state * 6364136223846793005ULL + 1442695040888963407ULL;
  return (long) (random_state >> 33);
}

/* ---- passwords */

/* Exit rather than return: no password may be accepted, and no useless
   one may be saved to the player database. */
char *crypt(const char *password, const char *salt)
{
  (void) password;
  (void) salt;
  win32_unsupported("crypt");
  exit(1);
}
