/* Check the Unix functions that the win32 directory provides.  Uses the
   loopback address only.  Runs itself again, with an argument, to check
   what is shared between processes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/shm.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <netinet/in.h>

static int failures;
#define CHECK(x) \
  do { if (!(x)) { failures++; \
    printf("line %d: %s (errno %d)\n", __LINE__, #x, errno); } } while (0)

#define KEY 987654              /* not one that a server uses */

static int readable(int fd, int ms)
{
  struct timeval timeout = { 0, ms * 1000 };
  fd_set fds;

  FD_ZERO(&fds);
  FD_SET(fd, &fds);
  if (select(fd + 1, &fds, NULL, NULL, &timeout) != 1) return 0;
  return FD_ISSET(fd, &fds) != 0;
}

static int step(int id, int by, int flags)
{
  struct sembuf sb = { 0, (short) by, (short) flags };
  return semop(id, &sb, 1);
}

static void test_files(void)
{
  static const char data[] = "a\nb\r\n\032c";
  char name[] = "test_win32.tmp", other[] = "test_win32.tmp2", buf[20];
  struct dirent *entry;
  int fd, fd2, found = 0;
  DIR *dir;

  fd = open(name, O_RDWR | O_CREAT | O_TRUNC, 0644);
  CHECK(fd >= 0);
  CHECK(write(fd, data, sizeof(data)) == sizeof(data));
  CHECK(lseek(fd, 0, SEEK_END) == sizeof(data));
  CHECK(lseek(fd, 0, SEEK_SET) == 0);
  CHECK(read(fd, buf, sizeof(buf)) == sizeof(data));
  CHECK(memcmp(buf, data, sizeof(data)) == 0);
  CHECK(pread(fd, buf, 1, 2) == 1 && buf[0] == 'b');
  CHECK(lseek(fd, 0, SEEK_CUR) == sizeof(data));

  fd2 = open(name, O_RDWR);
  CHECK(flock(fd, LOCK_EX | LOCK_NB) == 0);
  CHECK(flock(fd2, LOCK_EX | LOCK_NB) == -1 && errno == EWOULDBLOCK);
  CHECK(pread(fd2, buf, 1, 0) == 1);
  close(fd);
  CHECK(flock(fd2, LOCK_EX | LOCK_NB) == 0);
  CHECK(ftruncate(fd2, 0) == 0 && lseek(fd2, 0, SEEK_END) == 0);
  close(fd2);

  close(open(other, O_RDWR | O_CREAT, 0644));
  CHECK(rename(name, other) == 0);
  CHECK(access(name, F_OK) == -1 && access(other, R_OK) == 0);
  CHECK((dir = opendir(".")) != NULL);
  while (dir != NULL && (entry = readdir(dir)) != NULL)
    if (strcmp(entry->d_name, other) == 0) found = 1;
  if (dir != NULL) closedir(dir);
  CHECK(found);
  CHECK(unlink(other) == 0);
}

static void test_sockets(void)
{
  struct sockaddr_in addr;
  socklen_t len = sizeof(addr);
  struct timeval timeout = { 0, 20000 };
  int fds[2], l, c, s, spare, on = 1, error = 0;
  char buf[8];
  fd_set w;

  CHECK(pipe(fds) == 0);
  CHECK(!readable(fds[0], 10));
  CHECK(write(fds[1], "x", 1) == 1);
  CHECK(readable(fds[0], 1000));
  CHECK(read(fds[0], buf, sizeof(buf)) == 1 && buf[0] == 'x');
  CHECK(fcntl(fds[0], F_SETFL, O_NONBLOCK) == 0);
  CHECK(read(fds[0], buf, 1) == -1 && errno == EWOULDBLOCK);

  /* a copy goes on working after the first is closed */
  spare = open("NUL", O_RDWR);
  CHECK(dup2(fds[1], spare) == spare);
  close(fds[1]);
  CHECK(write(spare, "y", 1) == 1);
  CHECK(readable(fds[0], 1000));
  CHECK(read(fds[0], buf, 1) == 1 && buf[0] == 'y');
  close(spare);
  CHECK(readable(fds[0], 1000));
  CHECK(read(fds[0], buf, 1) == 0);
  close(fds[0]);
  CHECK(select(0, NULL, NULL, NULL, &timeout) == 0);

  l = socket(AF_INET, SOCK_STREAM, 0);
  CHECK(l >= 0);
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  CHECK(bind(l, (struct sockaddr *) &addr, sizeof(addr)) == 0);
  CHECK(getsockname(l, (struct sockaddr *) &addr, &len) == 0);
  CHECK(listen(l, 1) == 0);
  c = socket(AF_INET, SOCK_STREAM, 0);
  CHECK(connect(c, (struct sockaddr *) &addr, sizeof(addr)) == 0);
  s = accept(l, NULL, NULL);
  CHECK(s >= 0);
  CHECK(send(s, "hi", 2, 0) == 2);
  CHECK(readable(c, 1000) && recv(c, buf, sizeof(buf), 0) == 2);
  close(s);
  close(c);
  close(l);

  /* nothing listens there now; a refusal makes the socket writable */
  c = socket(AF_INET, SOCK_STREAM, 0);
  CHECK(ioctl(c, FIONBIO, &on) == 0);
  CHECK(connect(c, (struct sockaddr *) &addr, sizeof(addr)) == -1
        && errno == EINPROGRESS);
  FD_ZERO(&w);
  FD_SET(c, &w);
  timeout.tv_sec = 10;
  CHECK(select(c + 1, NULL, &w, NULL, &timeout) == 1 && FD_ISSET(c, &w));
  len = sizeof(error);
  CHECK(getsockopt(c, SOL_SOCKET, SO_ERROR, &error, &len) == 0
        && error == ECONNREFUSED);
  close(c);

  CHECK(getpeername(0, (struct sockaddr *) &addr, &len) == -1
        && errno == ENOTSOCK);
}

static void test_ipc(const char *self)
{
  union { int val; void *buf; } arg;
  int id, id2, sem, i, *mem;

  CHECK(shmget(KEY, 0, 0) == -1 && errno == ENOENT);
  id = shmget(KEY, 100000, IPC_CREAT | 0777);
  CHECK(id >= 0);
  CHECK(shmget(KEY, 0, 0) == id);
  CHECK(shmget(KEY, 100, IPC_CREAT | IPC_EXCL) == -1 && errno == EEXIST);
  mem = shmat(id, 0, 0);
  CHECK(mem != (void *) -1);
  for (i = 0; i < 25000 && mem[i] == 0; i++) ;
  CHECK(i == 25000);

  sem = semget(KEY, 2, IPC_CREAT | 0600);
  CHECK(sem >= 0);
  arg.buf = NULL;
  arg.val = 1;
  CHECK(semctl(sem, 0, SETVAL, arg) == 0);
  CHECK(semctl(sem, 0, GETVAL) == 1 && semctl(sem, 1, GETVAL) == 0);
  CHECK(step(sem, -1, SEM_UNDO) == 0);
  CHECK(semctl(sem, 0, GETVAL) == 0);
  CHECK(step(sem, -1, SEM_UNDO | IPC_NOWAIT) == -1 && errno == EAGAIN);
  CHECK(step(sem, 1, SEM_UNDO) == 0);

  /* the child takes the semaphore, writes, and exits still holding it */
  mem[0] = 41;
  CHECK(waitpid(win32_spawnl(0, self, "test_win32", "child", NULL), &i, 0) > 0
        && i == 0);
  CHECK(mem[0] == 42);
  CHECK(semctl(sem, 0, GETVAL) == 1);

  /* once removed, the key is free but the memory stays while attached */
  CHECK(shmctl(id, IPC_RMID, NULL) == 0);
  CHECK(shmget(KEY, 0, 0) == -1 && errno == ENOENT);
  CHECK(mem[0] == 42);
  id2 = shmget(KEY, 100, IPC_CREAT);
  CHECK(id2 >= 0);
  CHECK(shmdt(mem) == 0);
  mem = shmat(id2, 0, 0);
  CHECK(mem != (void *) -1 && mem[0] == 0);
  CHECK(shmdt(mem) == 0 && shmctl(id2, IPC_RMID, NULL) == 0);
  CHECK(semctl(sem, 0, IPC_RMID) == 0);
  CHECK(semget(KEY, 2, 0) == -1 && errno == ENOENT);
}

static int child(void)
{
  int *mem = shmat(shmget(KEY, 0, 0), 0, 0);

  if (mem == (void *) -1 || mem[0] != 41) return 2;
  if (step(semget(KEY, 2, 0), -1, SEM_UNDO) != 0) return 3;
  mem[0]++;
  return 0;
}

static int volatile caught[32];

static void handler(int signum)
{
  caught[signum]++;
}

static double now(void)
{
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return tv.tv_sec + tv.tv_usec / 1e6;
}

/* wait for a child, and for the signal that says it has ended */
static int status_of(pid_t pid)
{
  int status = -1;
  CHECK(pid > 0);
  CHECK(waitpid(pid, &status, 0) == pid);
  return status;
}

/* what the child checks: its arguments, and the socket given to it */
static int args(int argc, char **argv)
{
  int type = 0;
  socklen_t len = sizeof(type);

  if (argc != 7 || strcmp(argv[2], "a b") || strcmp(argv[3], "")
      || strcmp(argv[4], "c\\\"d\"") || strcmp(argv[5], "e f\\")
      || strcmp(argv[6], "\\\\g\\h"))
    return 2;
  if (getsockopt(0, SOL_SOCKET, SO_TYPE, &type, &len) != 0
      || type != SOCK_STREAM)
    return 3;
  if (write(0, "hello", 5) != 5) return 4;
  if (write(1, "lost", 4) != 4) return 5;
  return 7;
}

/* tell the parent, then wait to be stopped, or answer SIGHUP */
static int waiter(int catches)
{
  if (catches) signal(SIGHUP, handler);
  signal(SIGUSR2, SIG_IGN);
  kill(getppid(), SIGUSR1);
  if (!catches) for (;;) ;      /* busy, so only the thread can end it */
  while (!caught[SIGHUP]) pause();
  return 9;
}

static void test_processes(const char *self)
{
  int fds[2], keep = dup(0), out = dup(1), status;
  char buf[8];
  pid_t pid;
  sigset_t set;

  signal(SIGCHLD, handler);
  signal(SIGUSR1, handler);
  CHECK(pipe(fds) == 0);
  CHECK(dup2(fds[1], 0) == 0);
  close(fds[1]);
  fflush(stdout);
  fcntl(1, F_SETFD, FD_CLOEXEC);
  pid = win32_spawnl(0, self, "test_win32", "args", "a b", "", "c\\\"d\"",
                     "e f\\", "\\\\g\\h", NULL);
  dup2(out, 1);
  close(out);
  dup2(keep, 0);
  close(keep);
  status = status_of(pid);
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 7);
  CHECK(caught[SIGCHLD] == 1);
  CHECK(readable(fds[0], 1000));
  CHECK(read(fds[0], buf, sizeof(buf)) == 5 && memcmp(buf, "hello", 5) == 0);
  /* no other process has the socket now */
  CHECK(readable(fds[0], 1000) && read(fds[0], buf, 1) == 0);
  close(fds[0]);

  CHECK(win32_spawnl(0, "no such program", "x", NULL) == -1
        && errno == ENOENT);
  CHECK(waitpid(-1, NULL, WNOHANG) == -1 && errno == ECHILD);
  CHECK(fork() == -1 && errno == ENOSYS);
  status = status_of(win32_spawnl(WIN32_QUIET, self, "test_win32", "crypt",
                                  NULL));
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 1);

  /* a signal without a handler ends a process, and kill() sees that */
  pid = win32_spawnl(0, self, "test_win32", "waiter", NULL);
  while (!caught[SIGUSR1]) pause();
  CHECK(waitpid(pid, NULL, WNOHANG) == 0);
  CHECK(kill(pid, 0) == 0 && kill(pid, SIGUSR2) == 0);
  usleep(50000);
  CHECK(kill(pid, 0) == 0 && kill(pid, SIGTERM) == 0);
  status = status_of(pid);
  CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
  CHECK(kill(pid, 0) == -1 && errno == ESRCH);

  caught[SIGUSR1] = 0;
  pid = win32_spawnl(0, self, "test_win32", "catcher", NULL);
  while (!caught[SIGUSR1]) pause();
  CHECK(kill(pid, SIGHUP) == 0);
  status = status_of(pid);
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 9);

  /* a signal that is blocked waits */
  caught[SIGUSR1] = 0;
  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);
  sigprocmask(SIG_BLOCK, &set, NULL);
  CHECK(kill(getpid(), SIGUSR1) == 0);
  CHECK(usleep(50000) == 0 && caught[SIGUSR1] == 0);
  sigprocmask(SIG_UNBLOCK, &set, NULL);
  CHECK(caught[SIGUSR1] == 1);

  /* no server has process 4, which is Windows itself */
  CHECK(kill(4, SIGTERM) == -1 && errno == ESRCH);
}

/* the clock must keep to 50 a second, even if we are late now and then */
static void test_clock(void)
{
  struct itimerval timer = { { 0, 20000 }, { 0, 20000 } };
  struct timeval timeout = { 5, 0 };
  int fds[2];
  double start;
  fd_set r;

  caught[SIGALRM] = 0;
  signal(SIGALRM, handler);
  start = now();
  CHECK(setitimer(ITIMER_REAL, &timer, NULL) == 0);
  while (caught[SIGALRM] < 100) {
    pause();
    if (caught[SIGALRM] % 20 == 10) Sleep(50);
  }
  printf("100 ticks of 20 ms took %.4f s\n", now() - start);
  CHECK(now() - start > 1.99 && now() - start < 2.02);

  /* a tick ends select() early, but not if something is ready */
  CHECK(pipe(fds) == 0);
  FD_ZERO(&r);
  FD_SET(fds[0], &r);
  CHECK(select(fds[0] + 1, &r, NULL, NULL, &timeout) == -1 && errno == EINTR);
  FD_ZERO(&r);
  FD_SET(fds[0], &r);
  CHECK(select(fds[0] + 1, &r, NULL, NULL, NULL) == -1 && errno == EINTR);
  write(fds[1], "x", 1);
  Sleep(30);
  FD_ZERO(&r);
  FD_SET(fds[0], &r);
  CHECK(select(fds[0] + 1, &r, NULL, NULL, &timeout) == 1);
  close(fds[0]);
  close(fds[1]);

  memset(&timer, 0, sizeof(timer));
  setitimer(ITIMER_REAL, &timer, NULL);
  usleep(30000);
  caught[SIGALRM] = 0;
  usleep(60000);
  CHECK(caught[SIGALRM] == 0);
  alarm(1);
  start = now();
  pause();
  CHECK(caught[SIGALRM] == 1 && now() - start > 0.98 && now() - start < 1.2);
}

/* ---- many processes using one lock */

#define WORKERS 12
#define TURNS 20000

static int worker(void)
{
  int *mem = shmat(shmget(KEY, 0, 0), 0, 0), sem = semget(KEY, 1, 0), i;

  for (i = 0; i < TURNS; i++) {
    if (step(sem, -1, SEM_UNDO) != 0) return 1;
    if (mem[1]++ != 0) mem[2]++;        /* somebody else is here */
    mem[0]++;
    mem[1]--;
    if (step(sem, 1, SEM_UNDO) != 0) return 1;
  }
  return 0;
}

/* take and release the lock until killed, which is often while holding it */
static int victim(void)
{
  int *mem = shmat(shmget(KEY, 0, 0), 0, 0), sem = semget(KEY, 1, 0);
  int i = 0;

  mem[3]++;
  for (;;) {
    if (step(sem, -1, SEM_UNDO) != 0) return 1;
    mem[4] = getpid();
    if (++i % 64 == 0) Sleep(1);
    mem[4] = 0;
    if (step(sem, 1, SEM_UNDO) != 0) return 1;
  }
}

static void test_contention(const char *self)
{
  union { int val; void *buf; } arg;
  int id = shmget(KEY, 100, IPC_CREAT), sem = semget(KEY, 1, IPC_CREAT);
  int *mem = shmat(id, 0, 0), i, held = 0;
  pid_t pids[WORKERS];
  double start, took, longest = 0;

  arg.buf = NULL;
  arg.val = 1;
  semctl(sem, 0, SETVAL, arg);
  start = now();
  for (i = 0; i < WORKERS; i++)
    pids[i] = win32_spawnl(0, self, "test_win32", "worker", NULL);
  for (i = 0; i < WORKERS; i++) CHECK(status_of(pids[i]) == 0);
  printf("%d processes took the lock %d times in %.2f s\n", WORKERS, mem[0],
         now() - start);
  CHECK(mem[0] == WORKERS * TURNS);
  CHECK(mem[2] == 0);
  CHECK(semctl(sem, 0, GETVAL) == 1);

  for (i = 0; i < 40; i++) {
    mem[3] = mem[4] = 0;
    pids[0] = win32_spawnl(0, self, "test_win32", "victim", NULL);
    while (mem[3] == 0) usleep(1000);
    usleep(1000 + i * 37);
    kill(pids[0], SIGKILL);
    start = now();
    CHECK(step(sem, -1, SEM_UNDO) == 0);
    took = now() - start;
    if (took > longest) longest = took;
    if (mem[4] != 0) held++;
    CHECK(status_of(pids[0]) == SIGKILL);
    CHECK(semctl(sem, 0, GETVAL) == 0);
    CHECK(step(sem, 1, SEM_UNDO) == 0);
    CHECK(semctl(sem, 0, GETVAL) == 1);
  }
  printf("40 processes were killed, %d inside the lock; the longest wait "
         "after that was %.1f ms\n", held, longest * 1000);

  /* without SEM_UNDO a signal ends the wait, as the puck needs */
  arg.val = 0;
  semctl(sem, 0, SETVAL, arg);
  alarm(1);
  CHECK(step(sem, -1, 0) == -1 && errno == EINTR);
  CHECK(shmctl(id, IPC_RMID, NULL) == 0 && semctl(sem, 0, IPC_RMID) == 0);
}
static void test_others(void)
{
  struct timeval a, b;
  char *line = NULL;
  size_t size = 0;
  long us;
  FILE *f;

  CHECK(kill(getpid(), 0) == 0);
  gettimeofday(&a, NULL);
  usleep(50000);
  gettimeofday(&b, NULL);
  us = (b.tv_sec - a.tv_sec) * 1000000 + b.tv_usec - a.tv_usec;
  CHECK(us >= 40000 && us < 5000000);
  CHECK(labs((long) (time(NULL) - b.tv_sec)) <= 1);
  CHECK(strcasestr("The ADMIN password", "admin PASS") != NULL);
  CHECK(strcasestr("The", "admin") == NULL);

  f = tmpfile();
  CHECK(f != NULL);
  if (f == NULL) return;
  fputs("one\ntwo", f);
  rewind(f);
  CHECK(getline(&line, &size, f) == 4 && strcmp(line, "one\n") == 0);
  CHECK(getline(&line, &size, f) == 3 && strcmp(line, "two") == 0);
  CHECK(getline(&line, &size, f) == -1);
  free(line);
  fclose(f);
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "child") == 0) return child();
  if (argc > 1 && strcmp(argv[1], "crypt") == 0) {
    crypt("password", "salt");
    return 0;
  }
  if (argc > 1 && strcmp(argv[1], "args") == 0) return args(argc, argv);
  if (argc > 1 && strcmp(argv[1], "waiter") == 0) return waiter(0);
  if (argc > 1 && strcmp(argv[1], "catcher") == 0) return waiter(1);
  if (argc > 1 && strcmp(argv[1], "worker") == 0) return worker();
  if (argc > 1 && strcmp(argv[1], "victim") == 0) return victim();
  test_files();
  test_sockets();
  test_ipc(argv[0]);
  test_processes(argv[0]);
  test_clock();
  test_contention(argv[0]);
  test_others();
  printf("win32: %d failures\n", failures);
  return failures != 0;
}
