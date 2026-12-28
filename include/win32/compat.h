/* What the server expects of Unix, for building with MSVC.  CMake has the
   compiler include this before every source file, so that the server's
   own files need few changes.  The functions are in the win32 directory.

   Sockets are given small file descriptors, as on Unix, so that read(),
   write(), close(), dup2() and select() work on them.

   There is no fork().  Where the server uses it, _WIN32 selects a call of
   win32_spawn() or win32_thread() instead.

   What is not ported yet prints "not implemented on Windows yet" and
   fails; see win32/process.c for the list. */
#ifndef WIN32_COMPAT_H
#define WIN32_COMPAT_H

/* keep out parts of windows.h whose names clash with ours, such as ERROR */
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

/* struct timeval, u_char, u_short, u_int and u_long; this must come
   before the LONG and U_LONG macros of config.h */
#include <winsock2.h>
#include <ws2tcpip.h>

/* these must come before the macros below, which would spoil them */
#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>

/* robotd/defs.h has an enum of these */
#undef FALSE
#undef TRUE

/* used only to mark variables as unused; packed.h does the packing */
#define __attribute__(list)

typedef int pid_t;
typedef int uid_t;
typedef intptr_t ssize_t;
typedef unsigned short ushort;
typedef uint32_t in_addr_t;

/* ---- files, win32/files.c */

#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define S_IRWXU 0700

#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8

#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define FD_CLOEXEC 1
#define O_NONBLOCK 0x100000
#define O_NDELAY O_NONBLOCK
#define FNDELAY O_NONBLOCK

struct dirent { char d_name[260]; };
typedef struct win32_dir DIR;
DIR *opendir(const char *name);
struct dirent *readdir(DIR *dir);
int closedir(DIR *dir);

int win32_open(const char *name, int flags, ...);
int win32_access(const char *name, int mode);
int win32_stat(const char *name, struct stat *buf);
int win32_fstat(int fd, struct stat *buf);
int win32_setvbuf(FILE *file, char *buf, int mode, size_t size);
int win32_rename(const char *from, const char *to);
int link(const char *from, const char *to);
int flock(int fd, int operation);
int ftruncate(int fd, long size);
int fsync(int fd);
ssize_t pread(int fd, void *buf, size_t size, long offset);
ssize_t pwrite(int fd, const void *buf, size_t size, long offset);
ssize_t getline(char **line, size_t *size, FILE *file);
void setlinebuf(FILE *file);
int setenv(const char *name, const char *value, int overwrite);
char *strcasestr(const char *text, const char *find);

/* ---- sockets, win32/sockets.c */

int win32_read(int fd, void *buf, size_t size);
int win32_write(int fd, const void *buf, size_t size);
int win32_close(int fd);
int win32_dup2(int from, int to);
FILE *win32_fdopen(int fd, const char *mode);
int win32_socket(int family, int type, int protocol);
int win32_accept(int fd, struct sockaddr *addr, socklen_t *len);
int win32_bind(int fd, const struct sockaddr *addr, socklen_t len);
int win32_connect(int fd, const struct sockaddr *addr, socklen_t len);
int win32_listen(int fd, int backlog);
int win32_shutdown(int fd, int how);
int win32_getsockname(int fd, struct sockaddr *addr, socklen_t *len);
int win32_getpeername(int fd, struct sockaddr *addr, socklen_t *len);
int win32_getsockopt(int fd, int level, int name, void *val, socklen_t *len);
int win32_setsockopt(int fd, int level, int name, const void *val,
                     socklen_t len);
int win32_recv(int fd, void *buf, size_t size, int flags);
int win32_recvfrom(int fd, void *buf, size_t size, int flags,
                   struct sockaddr *addr, socklen_t *len);
int win32_send(int fd, const void *buf, size_t size, int flags);
int win32_sendto(int fd, const void *buf, size_t size, int flags,
                 const struct sockaddr *addr, socklen_t len);
int win32_select(int nfds, fd_set *r, fd_set *w, fd_set *e,
                 const struct timeval *timeout);
struct hostent *win32_gethostbyname(const char *name);
struct hostent *win32_gethostbyaddr(const void *addr, socklen_t len, int type);
int win32_gethostname(char *name, size_t size);
int pipe(int fds[2]);
int fcntl(int fd, int command, ...);
int ioctl(int fd, unsigned long request, ...);
int inet_aton(const char *name, struct in_addr *addr);
void herror(const char *text);

/* ---- shared memory and semaphores, win32/ipc.c */

typedef int key_t;

#define IPC_CREAT 01000
#define IPC_EXCL 02000
#define IPC_NOWAIT 04000
#define IPC_RMID 0
#define IPC_SET 1
#define IPC_STAT 2
#define GETVAL 12
#define SETVAL 16
#define SEM_UNDO 0x1000

struct ipc_perm { uid_t uid; unsigned short mode; };
struct shmid_ds { struct ipc_perm shm_perm; size_t shm_segsz; };
struct semid_ds { struct ipc_perm sem_perm; };
struct sembuf { unsigned short sem_num; short sem_op; short sem_flg; };

int shmget(key_t key, size_t size, int flags);
void *shmat(int id, const void *addr, int flags);
int shmdt(const void *addr);
int shmctl(int id, int command, struct shmid_ds *buf);
int semget(key_t key, int count, int flags);
int semop(int id, struct sembuf *ops, size_t count);
int semctl(int id, int number, int command, ...);

/* ---- signals and the interval timer, win32/signals.c */

#define SIGHUP 1
#define SIGQUIT 3
#define SIGTRAP 5
#define SIGIOT SIGABRT
#define SIGBUS 7
#define SIGKILL 9
#define SIGUSR1 10
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20

typedef unsigned int sigset_t;
struct sigaction {
  void (*sa_handler)(int);
  sigset_t sa_mask;
  int sa_flags;
};
#define SA_NOCLDSTOP 1
#define SA_RESTART 2
#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
#define sigemptyset(set) (*(set) = 0, 0)
#define sigaddset(set, signum) (*(set) |= 1u << (signum), 0)

typedef void (*win32_handler)(int);
win32_handler win32_signal(int signum, win32_handler handler);
int sigaction(int signum, const struct sigaction *new, struct sigaction *old);
int sigprocmask(int how, const sigset_t *set, sigset_t *old);
int kill(pid_t pid, int signum);
int pause(void);
unsigned int alarm(unsigned int seconds);

struct itimerval { struct timeval it_interval, it_value; };
#define ITIMER_REAL 0
int setitimer(int which, const struct itimerval *new, struct itimerval *old);

/* ---- time and processes, win32/process.c and win32/spawn.c */

struct rusage { int unused; };
#define WNOHANG 1
#define WUNTRACED 2
#define WIFEXITED(status) (((status) & 0x7f) == 0)
#define WEXITSTATUS(status) (((status) >> 8) & 0xff)
#define WIFSTOPPED(status) (((status) & 0xff) == 0x7f)
#define WSTOPSIG(status) WEXITSTATUS(status)
#define WIFSIGNALED(status) (!WIFEXITED(status) && !WIFSTOPPED(status))
#define WTERMSIG(status) ((status) & 0x7f)
#define WIFCONTINUED(status) ((status) == 0xffff)

/* Start a program with our descriptors 0 to 2, and no others; the
   arguments end with a NULL.  Returns the process id, or -1. */
pid_t win32_spawn(int flags, const char *path, char *const argv[]);
pid_t win32_spawnl(int flags, const char *path, ...);
#define WIN32_SEARCH 1          /* look for it in the PATH, as execlp() does */
#define WIN32_QUIET 2           /* give it the null device for all three */

/* Call a function in a new thread.  Returns a number that is not the id of
   a process but can be given to waitpid(), or -1. */
pid_t win32_thread(int (*function)(void *), void *arg);

pid_t fork(void);
#define vfork() fork()
pid_t waitpid(pid_t pid, int *status, int options);
pid_t wait3(int *status, int options, struct rusage *usage);
int win32_exec(const char *path);
pid_t getppid(void);
uid_t geteuid(void);
int setpgrp();
int nice(int increment);

unsigned int sleep(unsigned int seconds);
int usleep(unsigned int microseconds);
int gettimeofday(struct timeval *tv, void *timezone);
long random(void);
void srandom(unsigned int seed);
char *crypt(const char *password, const char *salt);

/* ---- the names that the server uses */

#ifndef WIN32_COMPAT_SOURCE

#define open(...) win32_open(__VA_ARGS__)
#define access(name, mode) win32_access(name, mode)
#define rename(from, to) win32_rename(from, to)
#define stat(name, buf) win32_stat(name, buf)
#define fstat(fd, buf) win32_fstat(fd, buf)
#define setvbuf(file, buf, mode, size) win32_setvbuf(file, buf, mode, size)
#define read(fd, buf, size) win32_read(fd, buf, size)
#define write(fd, buf, size) win32_write(fd, buf, size)
#define close(fd) win32_close(fd)
#define dup2(from, to) win32_dup2(from, to)
#define fdopen(fd, mode) win32_fdopen(fd, mode)
#define popen(command, mode) _popen(command, mode)
#define pclose(file) _pclose(file)

#define socket(family, type, protocol) win32_socket(family, type, protocol)
#define accept(fd, addr, len) win32_accept(fd, addr, len)
#define bind(fd, addr, len) win32_bind(fd, addr, len)
#define connect(fd, addr, len) win32_connect(fd, addr, len)
#define listen(fd, backlog) win32_listen(fd, backlog)
#define shutdown(fd, how) win32_shutdown(fd, how)
#define getsockname(fd, addr, len) win32_getsockname(fd, addr, len)
#define getpeername(fd, addr, len) win32_getpeername(fd, addr, len)
#define getsockopt(fd, level, name, val, len) \
  win32_getsockopt(fd, level, name, val, len)
#define setsockopt(fd, level, name, val, len) \
  win32_setsockopt(fd, level, name, val, len)
#define recv(fd, buf, size, flags) win32_recv(fd, buf, size, flags)
#define recvfrom(fd, buf, size, flags, addr, len) \
  win32_recvfrom(fd, buf, size, flags, addr, len)
#define send(fd, buf, size, flags) win32_send(fd, buf, size, flags)
#define sendto(fd, buf, size, flags, addr, len) \
  win32_sendto(fd, buf, size, flags, addr, len)
#define select(nfds, r, w, e, timeout) win32_select(nfds, r, w, e, timeout)
#define gethostbyname(name) win32_gethostbyname(name)
#define gethostbyaddr(addr, len, type) win32_gethostbyaddr(addr, len, type)
#define gethostname(name, size) win32_gethostname(name, size)

#define signal(signum, handler) win32_signal(signum, handler)
#define wait(status) waitpid(-1, status, 0)
#define execl(path, ...) win32_exec(path)
#define execlp(path, ...) win32_exec(path)
#define execv(path, argv) win32_exec(path)

#define bzero(p, size) memset((p), 0, (size))
#define bcopy(from, to, size) memmove((to), (from), (size))
#define index(s, c) strchr((s), (c))
#define rindex(s, c) strrchr((s), (c))
#define strcasecmp(a, b) _stricmp((a), (b))
#define strncasecmp(a, b, size) _strnicmp((a), (b), (size))

#endif /* WIN32_COMPAT_SOURCE */

#endif
