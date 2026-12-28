/* Shared by the files of this directory only. */
#ifndef WIN32_INTERNAL_H
#define WIN32_INTERNAL_H

/* say that a function is not ported, and set errno to ENOSYS */
void win32_unsupported(const char *name);

/* set errno from GetLastError() */
void win32_set_errno(void);

/* ---- sockets.c */

/* the socket behind a file descriptor, or INVALID_SOCKET if it is a file */
SOCKET win32_socket_of(int fd);

/* another handle for a socket, which programs we start may inherit */
SOCKET win32_socket_copy(SOCKET s);

/* use a socket that we inherited as the given descriptor */
void win32_socket_adopt(int fd, SOCKET s);

/* a socket that receives only what is sent on it, to end a select() */
SOCKET win32_socket_loop(void);

/* is a descriptor to be closed in the programs that we start? */
int win32_cloexec(int fd);

/* ---- signals.c */

#define SIGNALS 32

/* Each process has one of these in shared memory, named by its process id.
   A parent makes it before its child runs, so none of it can be missed. */
struct win32_block {
  LONG pending[SIGNALS];        /* signals sent but not yet received */
  LONG parent;                  /* process id */
  UINT64 socket[3];             /* for descriptors 0 to 2, or zero */
};

/* a process that we can send signals to */
struct win32_peer {
  DWORD pid;
  HANDLE process, map, event;
  struct win32_block *block;
};

int win32_peer_open(struct win32_peer *peer, DWORD pid, int create);
void win32_peer_close(struct win32_peer *peer);
struct win32_block *win32_self(void);

/* exit code of a process ended by a signal */
#define KILLED 0xE4E50000u

/* a signal has arrived for this process; may be called by any thread */
void win32_raise(int signum);

/* is a signal ignored? */
int win32_ignored(int signum);

/* Run the handlers of signals that have arrived, if this is the main thread,
   and return how many ran. */
int win32_deliver(void);

/* set when there may be handlers to run */
HANDLE win32_waiting(void);

/* the socket that becomes readable then, or INVALID_SOCKET for a thread
   that does not run handlers */
SOCKET win32_wake(void);

/* time since the system started, and how long to sleep, both in units of 100
   nanoseconds; returns 1 if a handler ran and so ended the sleep early */
LONGLONG win32_clock(void);
int win32_nap(LONGLONG duration);

#endif
