/* Starting programs and waiting for them on Windows, see
   include/win32/compat.h

   Windows has no fork().  Where the server would fork and then exec, it
   calls win32_spawn(), and where the child would go on running the server's
   own code it calls win32_thread().  waitpid() and SIGCHLD work for both. */
#include <stdarg.h>
#include "internal.h"

/* PROC_THREAD_ATTRIBUTE_HANDLE_LIST needs these, which compat.h removes */
#define FALSE 0
#define TRUE 1

struct child {
  struct child *next;
  struct win32_peer peer;       /* for a thread, only its id and handle */
  HANDLE wait;
  int is_thread, ended;
  DWORD code;
};

static SRWLOCK lock = SRWLOCK_INIT;     /* for the list */
static struct child *children;
static HANDLE child_ended;

/* ---- waiting */

/* forget a child that has ended; the caller has the lock */
static void forget(struct child *child)
{
  struct child **p;

  for (p = &children; *p != child; p = &(*p)->next) ;
  *p = child->next;
  UnregisterWait(child->wait);
  win32_peer_close(&child->peer);
  free(child);
}

/* Windows calls this in a thread of its own when a child ends */
static void CALLBACK on_end(void *arg, BOOLEAN timeout)
{
  struct child *child = arg;

  (void) timeout;
  AcquireSRWLockExclusive(&lock);
  if (child->is_thread) GetExitCodeThread(child->peer.process, &child->code);
  else GetExitCodeProcess(child->peer.process, &child->code);
  child->ended = 1;
  if (win32_ignored(SIGCHLD)) forget(child);
  win32_raise(SIGCHLD);
  ReleaseSRWLockExclusive(&lock);
  SetEvent(child_ended);
}

/* returns the process id, or -1 */
static pid_t add_child(struct win32_peer *peer, int is_thread)
{
  struct child *child = calloc(1, sizeof(*child));
  pid_t pid = (pid_t) peer->pid;

  if (child == NULL) return -1;
  child->peer = *peer;
  child->is_thread = is_thread;
  AcquireSRWLockExclusive(&lock);
  if (child_ended == NULL) child_ended = CreateEventA(NULL, 0, 0, NULL);
  child->next = children;
  children = child;
  if (!RegisterWaitForSingleObject(&child->wait, peer->process, on_end, child,
                                   INFINITE, WT_EXECUTEONLYONCE)) {
    win32_set_errno();
    children = child->next;
    free(child);
    pid = -1;
  }
  ReleaseSRWLockExclusive(&lock);
  return pid;
}

/* the status that Unix would give for an exit code */
static int status_of(DWORD code)
{
  if ((code & ~0xffu) == KILLED) return code & 0x7f;
  switch (code) {
  case EXCEPTION_ACCESS_VIOLATION:
  case EXCEPTION_STACK_OVERFLOW: return SIGSEGV;
  case EXCEPTION_ILLEGAL_INSTRUCTION: return SIGILL;
  case EXCEPTION_INT_DIVIDE_BY_ZERO: return SIGFPE;
  }
  if (code >= 0xC0000000u) return SIGABRT;
  return (code & 0xff) << 8;
}

pid_t waitpid(pid_t pid, int *status, int options)
{
  HANDLE handles[2];
  struct child *child;
  int found;

  for (;;) {
    found = 0;
    AcquireSRWLockExclusive(&lock);
    for (child = children; child != NULL; child = child->next) {
      if (pid != -1 && child->peer.pid != (DWORD) pid) continue;
      found = 1;
      if (!child->ended) continue;
      pid = (pid_t) child->peer.pid;
      if (status != NULL) *status = status_of(child->code);
      forget(child);
      ReleaseSRWLockExclusive(&lock);
      win32_deliver();          /* SIGCHLD comes before this returns */
      return pid;
    }
    ReleaseSRWLockExclusive(&lock);
    if (!found) {
      errno = ECHILD;
      return -1;
    }
    if (options & WNOHANG) return 0;
    handles[0] = child_ended;
    handles[1] = win32_waiting();
    if (WaitForMultipleObjects(2, handles, 0, INFINITE) == WAIT_OBJECT_0 + 1)
      win32_deliver();
  }
}

pid_t wait3(int *status, int options, struct rusage *usage)
{
  (void) usage;
  return waitpid(-1, status, options);
}

pid_t getppid(void)
{
  return (pid_t) win32_self()->parent;
}

/* ---- threads */

struct task { int (*function)(void *); void *arg; };

static unsigned __stdcall run_task(void *arg)
{
  struct task task = *(struct task *) arg;

  free(arg);
  return (unsigned) task.function(task.arg);
}

pid_t win32_thread(int (*function)(void *), void *arg)
{
  struct task *task = malloc(sizeof(*task));
  struct win32_peer peer = {0};
  unsigned id;
  pid_t pid;

  if (task == NULL) return -1;
  task->function = function;
  task->arg = arg;
  peer.process = (HANDLE) _beginthreadex(NULL, 0, run_task, task,
                                         CREATE_SUSPENDED, &id);
  if (peer.process == NULL) {
    free(task);
    return -1;
  }
  peer.pid = id;
  pid = add_child(&peer, 1);
  ResumeThread(peer.process);
  return pid;
}

/* ---- programs */

/* the full name of a program, which need not be given with its .exe */
static int find_program(int flags, const char *path, char *name, DWORD size)
{
  char with[MAX_PATH];
  DWORD len;

  if ((flags & WIN32_SEARCH) && strpbrk(path, "/\\") == NULL) {
    len = SearchPathA(NULL, path, ".exe", size, name, NULL);
  } else {
    DWORD attributes = GetFileAttributesA(path);
    if (attributes == INVALID_FILE_ATTRIBUTES
        || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
      snprintf(with, sizeof(with), "%s.exe", path);
      path = with;
      if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
        win32_set_errno();
        return -1;
      }
    }
    len = GetFullPathNameA(path, size, name, NULL);
  }
  if (len > 0 && len < size) return 0;
  errno = ENOENT;
  return -1;
}

/* Add an argument to a command line, quoted so that the C library of the
   program divides the line as we do: backslashes are ordinary, unless there
   is a quote after them.  Returns the new end, or NULL if out of space. */
static char *add_argument(char *p, char *end, const char *arg)
{
  int slashes = 0;

  if (end - p < 2 * (ptrdiff_t) strlen(arg) + 4) return NULL;
  *p++ = '"';
  for (; *arg != '\0'; arg++) {
    if (*arg == '"')
      for (slashes++; slashes > 0; slashes--) *p++ = '\\';
    slashes = *arg == '\\' ? slashes + 1 : 0;
    *p++ = *arg;
  }
  while (slashes-- > 0) *p++ = '\\';
  *p++ = '"';
  *p++ = ' ';
  *p = '\0';
  return p;
}

/* The handle to give a program for one of its standard descriptors.  A
   socket goes in the block instead, as the C library cannot take one. */
static HANDLE handle_for(int flags, int fd, SOCKET *socket)
{
  SECURITY_ATTRIBUTES inherit = { sizeof(inherit), NULL, 1 };
  HANDLE handle = INVALID_HANDLE_VALUE, us = GetCurrentProcess(), copy;

  *socket = INVALID_SOCKET;
  if (!(flags & WIN32_QUIET) && !win32_cloexec(fd)) {
    SOCKET s = win32_socket_of(fd);
    if (s != INVALID_SOCKET) *socket = win32_socket_copy(s);
    else handle = (HANDLE) _get_osfhandle(fd);
  }
  /* -2 is a standard descriptor with nothing behind it */
  if (handle != INVALID_HANDLE_VALUE && handle != (HANDLE) -2
      && DuplicateHandle(us, handle, us, &copy, 0, 1, DUPLICATE_SAME_ACCESS))
    return copy;
  return CreateFileA("NUL", GENERIC_READ | GENERIC_WRITE,
                     FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                     OPEN_EXISTING, 0, NULL);
}

/* Start a program, giving it descriptors 0 to 2 and no other handles, and
   return its process id, or -1. */
pid_t win32_spawn(int flags, const char *path, char *const argv[])
{
  char name[MAX_PATH], line[8192], *p = line;
  union { char space[128]; void *align; } list;
  SIZE_T list_size = sizeof(list);
  STARTUPINFOEXA start = {0};
  PROCESS_INFORMATION info;
  struct win32_peer peer = {0};
  SOCKET sockets[3];
  HANDLE handles[6];
  int i, count = 3, made = 0;
  pid_t pid = -1;

  if (find_program(flags, path, name, sizeof(name)) != 0) return -1;
  for (i = 0; argv[i] != NULL; i++) {
    p = add_argument(p, line + sizeof(line), argv[i]);
    if (p == NULL) {
      errno = E2BIG;
      return -1;
    }
  }
  for (i = 0; i < 3; i++) {
    handles[i] = handle_for(flags, i, &sockets[i]);
    if (sockets[i] != INVALID_SOCKET) handles[count++] = (HANDLE) sockets[i];
  }

  start.StartupInfo.cb = sizeof(start);
  start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  start.StartupInfo.hStdInput = handles[0];
  start.StartupInfo.hStdOutput = handles[1];
  start.StartupInfo.hStdError = handles[2];
  start.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST) &list;
  if (InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0,
                                        &list_size)) {
    made = UpdateProcThreadAttribute(start.lpAttributeList, 0,
                                     PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                     handles, count * sizeof(handles[0]),
                                     NULL, NULL)
      && CreateProcessA(name, line, NULL, NULL, 1,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW
                        | EXTENDED_STARTUPINFO_PRESENT,
                        NULL, NULL, &start.StartupInfo, &info);
    if (!made) win32_set_errno();
    DeleteProcThreadAttributeList(start.lpAttributeList);
  } else {
    win32_set_errno();
  }

  if (made) {
    peer.process = info.hProcess;
    if (win32_peer_open(&peer, info.dwProcessId, 1) == 0) {
      peer.block->parent = (LONG) GetCurrentProcessId();
      for (i = 0; i < 3; i++)
        if (sockets[i] != INVALID_SOCKET) peer.block->socket[i] = sockets[i];
      pid = add_child(&peer, 0);
    } else {
      win32_set_errno();
    }
    if (pid != -1) {
      ResumeThread(info.hThread);
    } else {
      TerminateProcess(info.hProcess, 1);
      win32_peer_close(&peer);
    }
    CloseHandle(info.hThread);
  }

  /* the program has its own copies of these */
  for (i = 0; i < 3; i++) {
    CloseHandle(handles[i]);
    if (sockets[i] != INVALID_SOCKET) closesocket(sockets[i]);
  }
  return pid;
}

pid_t win32_spawnl(int flags, const char *path, ...)
{
  char *argv[32];
  va_list ap;
  int i = 0;

  va_start(ap, path);
  do argv[i] = va_arg(ap, char *); while (argv[i] != NULL && ++i < 31);
  va_end(ap);
  argv[i] = NULL;
  return win32_spawn(flags, path, argv);
}
