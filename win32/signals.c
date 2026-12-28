/* Unix signals and interval timers for Windows, see include/win32/compat.h

   kill() counts the signal in a block of memory that it shares with the
   other process, and sets an event.  A thread in that process waits for the
   event.  If the signal has a handler the thread passes it to the main
   thread, which runs it when it next calls select(), pause(), sleep(),
   usleep() or waitpid(), and those then fail with EINTR as on Unix.  So a
   handler never interrupts the server's own code.  If the signal has no
   handler the thread ends the process, whatever the main thread is doing.

   Only processes of this server can be sent signals. */
#include "internal.h"

static struct win32_peer self;
static DWORD main_thread;
static HANDLE waiting;                    /* there may be handlers to run */
static SOCKET volatile wake = INVALID_SOCKET;   /* the same, for select() */
static win32_handler volatile handlers[SIGNALS];
static LONG volatile caught[SIGNALS];     /* times to run each handler */
static sigset_t blocked, running;

/* ---- the block of a process */

void win32_peer_close(struct win32_peer *peer)
{
  if (peer->block != NULL) UnmapViewOfFile(peer->block);
  if (peer->map != NULL) CloseHandle(peer->map);
  if (peer->event != NULL) CloseHandle(peer->event);
  /* last, as Windows can use the process id again after this */
  if (peer->process != NULL) CloseHandle(peer->process);
  memset(peer, 0, sizeof(*peer));
}

/* returns 0 for success; the caller gives the process handle, if needed */
int win32_peer_open(struct win32_peer *peer, DWORD pid, int create)
{
  char name[64];

  peer->pid = pid;
  snprintf(name, sizeof(name), "Local\\netrek-process-%lu", pid);
  if (create)
    peer->map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                   0, sizeof(struct win32_block), name);
  else
    peer->map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, 0, name);
  if (peer->map == NULL) return -1;
  peer->block = MapViewOfFile(peer->map, FILE_MAP_ALL_ACCESS, 0, 0,
                              sizeof(struct win32_block));
  if (peer->block == NULL) return -1;
  snprintf(name, sizeof(name), "Local\\netrek-signal-%lu", pid);
  peer->event = CreateEventA(NULL, 0, 0, name);
  return peer->event == NULL ? -1 : 0;
}

struct win32_block *win32_self(void)
{
  return self.block;
}

/* ---- receiving */

HANDLE win32_waiting(void)
{
  return waiting;
}

SOCKET win32_wake(void)
{
  if (GetCurrentThreadId() != main_thread) return INVALID_SOCKET;
  if (wake == INVALID_SOCKET) wake = win32_socket_loop();
  return wake;
}

int win32_ignored(int signum)
{
  return handlers[signum] == SIG_IGN;
}

void win32_raise(int signum)
{
  if (handlers[signum] == SIG_IGN) return;
  if (handlers[signum] == SIG_DFL) {
    if (signum == SIGCHLD || signum == SIGCONT) return;
    TerminateProcess(GetCurrentProcess(), KILLED | signum);
  }
  /* A clock tick must not be lost while the main thread is busy.  Of the
     others, Unix too keeps only one until it is handled. */
  if (signum == SIGALRM) InterlockedIncrement(&caught[signum]);
  else InterlockedExchange(&caught[signum], 1);
  SetEvent(waiting);
  if (wake != INVALID_SOCKET) send(wake, "", 1, 0);
}

int win32_deliver(void)
{
  int signum, count = 0;
  char buf[64];
  LONG n;

  if (GetCurrentThreadId() != main_thread) return 0;
  ResetEvent(waiting);
  if (wake != INVALID_SOCKET)
    while (recv(wake, buf, sizeof(buf), 0) > 0) ;
  for (signum = 1; signum < SIGNALS; signum++) {
    sigset_t bit = 1u << signum;
    if ((blocked | running) & bit) continue;
    while ((n = InterlockedExchange(&caught[signum], 0)) > 0) {
      while (n-- > 0) {
        win32_handler handler = handlers[signum];
        if (handler == SIG_IGN || handler == SIG_DFL) break;
        running |= bit;
        handler(signum);
        running &= ~bit;
        count++;
      }
    }
  }
  return count;
}

static DWORD WINAPI receive(void *unused)
{
  int signum;
  LONG n;

  (void) unused;
  for (;;) {
    WaitForSingleObject(self.event, INFINITE);
    for (signum = 1; signum < SIGNALS; signum++)
      for (n = InterlockedExchange(&self.block->pending[signum], 0); n > 0; n--)
        win32_raise(signum);
  }
}

/* control-C, or the end of the console or login session */
static BOOL WINAPI console(DWORD type)
{
  int signum = type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT ? SIGINT
                                                                : SIGTERM;
  if (handlers[signum] == SIG_DFL) return 0;
  win32_raise(signum);
  /* Windows ends the process when this returns, except for control-C */
  if (signum == SIGTERM) Sleep(10000);
  return 1;
}

/* ---- the functions of Unix */

/* the C library sends these, for a fault of the program */
static int is_fault(int signum)
{
  return signum == SIGILL || signum == SIGFPE || signum == SIGSEGV
    || signum == SIGABRT;
}

win32_handler win32_signal(int signum, win32_handler handler)
{
  win32_handler was;

  if (signum < 1 || signum >= SIGNALS) {
    errno = EINVAL;
    return SIG_ERR;
  }
  if (is_fault(signum)) return signal(signum, handler);
  was = handlers[signum];
  handlers[signum] = handler;
  return was;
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

int sigprocmask(int how, const sigset_t *set, sigset_t *old)
{
  if (old != NULL) *old = blocked;
  if (set == NULL) return 0;
  switch (how) {
  case SIG_BLOCK: blocked |= *set; break;
  case SIG_UNBLOCK: blocked &= ~*set; break;
  case SIG_SETMASK: blocked = *set; break;
  default: errno = EINVAL; return -1;
  }
  win32_deliver();
  return 0;
}

int kill(pid_t pid, int signum)
{
  /* the daemon signals each player many times a second, so remember them */
  static struct win32_peer peers[64];
  struct win32_peer *peer;

  if (pid <= 0 || signum < 0 || signum >= SIGNALS
      || signum == SIGSTOP || signum == SIGTSTP) {
    errno = EINVAL;
    return -1;
  }
  peer = &peers[pid / 4 % 64];
  if (peer->pid != (DWORD) pid
      || WaitForSingleObject(peer->process, 0) != WAIT_TIMEOUT) {
    win32_peer_close(peer);
    peer->process = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, 0,
                                (DWORD) pid);
    if (peer->process == NULL
        || WaitForSingleObject(peer->process, 0) != WAIT_TIMEOUT
        || win32_peer_open(peer, (DWORD) pid, 0) != 0) {
      win32_peer_close(peer);
      errno = ESRCH;
      return -1;
    }
  }
  if (signum == SIGKILL) {
    TerminateProcess(peer->process, KILLED | SIGKILL);
  } else if (signum != 0) {
    InterlockedIncrement(&peer->block->pending[signum]);
    SetEvent(peer->event);
  }
  return 0;
}

/* ---- waiting */

LONGLONG win32_clock(void)
{
  LARGE_INTEGER count, second;

  QueryPerformanceFrequency(&second);
  QueryPerformanceCounter(&count);
  return count.QuadPart / second.QuadPart * 10000000
    + count.QuadPart % second.QuadPart * 10000000 / second.QuadPart;
}

/* the usual timers of Windows are only good to about 16 milliseconds */
static HANDLE new_timer(void)
{
  HANDLE timer = CreateWaitableTimerExW(NULL, NULL,
                                        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_ALL_ACCESS);
  if (timer == NULL) timer = CreateWaitableTimerW(NULL, 0, NULL);
  return timer;
}

static void set_timer(HANDLE timer, LONGLONG duration)
{
  LARGE_INTEGER due;

  due.QuadPart = duration > 0 ? -duration : 0;
  SetWaitableTimer(timer, &due, 0, NULL, NULL, 0);
}

int win32_nap(LONGLONG duration)
{
  static HANDLE handles[2];

  if (GetCurrentThreadId() != main_thread) {
    Sleep((DWORD) ((duration + 9999) / 10000));
    return 0;
  }
  win32_deliver();
  if (handles[0] == NULL) handles[0] = new_timer();
  handles[1] = waiting;
  set_timer(handles[0], duration);
  while (WaitForMultipleObjects(2, handles, 0, INFINITE) == WAIT_OBJECT_0 + 1)
    if (win32_deliver() > 0) return 1;
  return 0;
}

int pause(void)
{
  while (win32_deliver() == 0) WaitForSingleObject(waiting, INFINITE);
  errno = EINTR;
  return -1;
}

unsigned int sleep(unsigned int seconds)
{
  return win32_nap(seconds * 10000000LL) ? 1 : 0;
}

int usleep(unsigned int microseconds)
{
  if (!win32_nap(microseconds * 10LL)) return 0;
  errno = EINTR;
  return -1;
}

/* ---- the interval timer */

static SRWLOCK timer_lock = SRWLOCK_INIT;
static HANDLE timer_changed;
static LONGLONG timer_first, timer_interval;    /* first is zero for off */

/* Each tick is due at a multiple of the interval after the first, however
   late this thread was for the one before, so the rate does not drift. */
static DWORD WINAPI run_timer(void *unused)
{
  HANDLE handles[2];
  LONGLONG next = 0, interval = 0, now;

  (void) unused;
  handles[0] = timer_changed;
  handles[1] = new_timer();
  for (;;) {
    if (next != 0) set_timer(handles[1], next - win32_clock());
    if (WaitForMultipleObjects(next != 0 ? 2 : 1, handles, 0, INFINITE)
        == WAIT_OBJECT_0) {
      AcquireSRWLockShared(&timer_lock);
      next = timer_first;
      interval = timer_interval;
      ReleaseSRWLockShared(&timer_lock);
      continue;
    }
    now = win32_clock();
    if (now < next) continue;
    win32_raise(SIGALRM);
    if (interval == 0) {
      next = 0;
    } else {
      next += interval;
      /* as on Unix, ticks that were missed altogether are not made up */
      if (next <= now) next += ((now - next) / interval + 1) * interval;
    }
  }
}

static LONGLONG duration_of(const struct timeval *tv)
{
  return tv->tv_sec * 10000000LL + tv->tv_usec * 10LL;
}

int setitimer(int which, const struct itimerval *new, struct itimerval *old)
{
  LONGLONG first = duration_of(&new->it_value);

  if (which != ITIMER_REAL || old != NULL) {
    errno = EINVAL;
    return -1;
  }
  AcquireSRWLockExclusive(&timer_lock);
  timer_first = first != 0 ? win32_clock() + first : 0;
  timer_interval = duration_of(&new->it_interval);
  ReleaseSRWLockExclusive(&timer_lock);
  if (timer_changed == NULL) {
    HANDLE thread;
    timer_changed = CreateEventA(NULL, 0, 0, NULL);
    thread = CreateThread(NULL, 0, run_timer, NULL, 0, NULL);
    if (thread == NULL) {
      win32_set_errno();
      return -1;
    }
    CloseHandle(thread);
  }
  SetEvent(timer_changed);
  return 0;
}

unsigned int alarm(unsigned int seconds)
{
  struct itimerval timer = { { 0, 0 }, { 0, 0 } };

  timer.it_value.tv_sec = (long) seconds;
  setitimer(ITIMER_REAL, &timer, NULL);
  return 0;
}

/* ---- starting */

/* As on Unix, a bad argument to a C library function is an error for the
   caller to see, and not the end of the program. */
static void bad_argument(const wchar_t *expression, const wchar_t *function,
                         const wchar_t *file, unsigned int line,
                         uintptr_t reserved)
{
  (void) expression, (void) function, (void) file, (void) line;
  (void) reserved;
}

/* the C library calls this before main() */
static void __cdecl begin(void)
{
  HANDLE thread = NULL;
  int fd;

  _set_invalid_parameter_handler(bad_argument);
  /* no windows to report a fault, as nobody may be there to close them */
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  _set_abort_behavior(0, _CALL_REPORTFAULT);
  main_thread = GetCurrentThreadId();
  waiting = CreateEventA(NULL, 1, 0, NULL);
  if (waiting != NULL && win32_peer_open(&self, GetCurrentProcessId(), 1) == 0)
    thread = CreateThread(NULL, 0, receive, NULL, 0, NULL);
  if (thread == NULL) {
    fprintf(stderr, "cannot prepare for signals: error %lu\n", GetLastError());
    _exit(1);
  }
  CloseHandle(thread);
  SetConsoleCtrlHandler(console, 1);
  for (fd = 0; fd < 3; fd++)
    if (self.block->socket[fd] != 0)
      win32_socket_adopt(fd, (SOCKET) self.block->socket[fd]);
}

#pragma section(".CRT$XCU", read)
__declspec(allocate(".CRT$XCU")) void (__cdecl *win32_begin)(void) = begin;
/* the linker would leave it out, as nothing refers to it */
#pragma comment(linker, "/include:win32_begin")
