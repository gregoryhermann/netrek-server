/* Unix time, process and signal functions for Windows, see
   include/win32/compat.h

   Not implemented yet, so these say so and fail:

     fork, execl, execlp, execv    starting other programs
     setitimer, alarm, pause       the clock
     signal, sigaction, kill       signals that Windows does not have
     getppid, setpgrp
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

/* without fork() there are never any children to wait for */
pid_t win32_wait(void)
{
  errno = ECHILD;
  return -1;
}

pid_t waitpid(pid_t pid, int *status, int options)
{
  (void) pid;
  (void) status;
  (void) options;
  return win32_wait();
}

pid_t wait3(int *status, int options, struct rusage *usage)
{
  (void) status;
  (void) options;
  (void) usage;
  return win32_wait();
}

pid_t getppid(void)
{
  win32_unsupported("getppid");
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

/* ---- signals */

/* the signals that the C library has, but only within a process */
static int in_library(int signum)
{
  switch (signum) {
  case SIGINT: case SIGILL: case SIGFPE: case SIGSEGV:
  case SIGTERM: case SIGBREAK: case SIGABRT:
    return 1;
  }
  return 0;
}

win32_handler win32_signal(int signum, win32_handler handler)
{
  static unsigned int told;
  char text[40];

  if (in_library(signum)) return signal(signum, handler);
  if (signum < 1 || signum > 31) {
    errno = EINVAL;
    return SIG_ERR;
  }
  /* the others never arrive, so there is nothing to ignore */
  if (handler == SIG_DFL || handler == SIG_IGN) return SIG_DFL;
  if (!(told & 1u << signum)) {
    told |= 1u << signum;
    snprintf(text, sizeof(text), "handler for signal %d", signum);
    win32_unsupported(text);
  }
  errno = ENOSYS;
  return SIG_ERR;
}

int sigaction(int signum, const struct sigaction *new, struct sigaction *old)
{
  win32_handler was;

  if (new == NULL) {
    errno = EINVAL;
    return -1;
  }
  was = win32_signal(signum, new->sa_handler);
  if (was == SIG_ERR) return -1;
  if (old != NULL) {
    memset(old, 0, sizeof(*old));
    old->sa_handler = was;
  }
  return 0;
}

/* the server blocks only SIGCHLD, which never arrives */
int sigprocmask(int how, const sigset_t *set, sigset_t *old)
{
  (void) how;
  if (old != NULL) *old = 0;
  if (set != NULL && *set & ~(1u << SIGCHLD)) {
    win32_unsupported("sigprocmask");
    return -1;
  }
  return 0;
}

/* only signal zero, to ask if a process exists, and SIGKILL */
int kill(pid_t pid, int signum)
{
  HANDLE process;
  int alive;

  if (pid <= 0 || (signum != 0 && signum != SIGKILL)) {
    char text[60];
    snprintf(text, sizeof(text), "kill of %d with signal %d", pid, signum);
    win32_unsupported(text);
    return -1;
  }
  process = OpenProcess(SYNCHRONIZE | (signum ? PROCESS_TERMINATE : 0), 0,
                        (DWORD) pid);
  if (process == NULL) {
    errno = GetLastError() == ERROR_ACCESS_DENIED ? EPERM : ESRCH;
    return -1;
  }
  alive = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
  if (alive && signum) alive = TerminateProcess(process, 1);
  CloseHandle(process);
  if (alive) return 0;
  errno = ESRCH;
  return -1;
}

/* callers wait here for ever for a signal, so do not return to them */
int pause(void)
{
  win32_unsupported("pause");
  exit(1);
}

/* the caller could wait for ever without the alarm */
unsigned int alarm(unsigned int seconds)
{
  if (seconds == 0) return 0;
  win32_unsupported("alarm");
  exit(1);
}

int setitimer(int which, const struct itimerval *new, struct itimerval *old)
{
  (void) which;
  (void) old;
  /* turning it off is easy */
  if (new->it_value.tv_sec == 0 && new->it_value.tv_usec == 0) return 0;
  win32_unsupported("setitimer");
  return -1;
}

/* ---- time */

unsigned int sleep(unsigned int seconds)
{
  Sleep(seconds * 1000);
  return 0;
}

int usleep(unsigned int microseconds)
{
  Sleep((microseconds + 999) / 1000);
  return 0;
}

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
