/* Check the Unix functions that the win32 directory provides.  Uses the
   loopback address only.  Runs itself again as "test_win32 child" to
   check what is shared between processes, and "test_win32 crypt". */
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
  CHECK(_spawnl(_P_WAIT, self, "test_win32", "child", NULL) == 0);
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

static void handler(int signum)
{
  (void) signum;
}

/* what is not ported must fail, and not seem to work */
static void test_unsupported(const char *self)
{
  struct itimerval timer = { { 0, 100000 }, { 0, 100000 } };

  CHECK(fork() == -1 && errno == ENOSYS);
  CHECK(execl("prog", "prog", NULL) == -1 && errno == ENOSYS);
  CHECK(signal(SIGALRM, handler) == SIG_ERR && errno == ENOSYS);
  CHECK(signal(SIGALRM, SIG_IGN) != SIG_ERR);
  CHECK(setitimer(ITIMER_REAL, &timer, NULL) == -1 && errno == ENOSYS);
  CHECK(kill(getpid(), SIGTERM) == -1 && errno == ENOSYS);
  CHECK(waitpid(-1, NULL, WNOHANG) == -1 && errno == ECHILD);
  CHECK(_spawnl(_P_WAIT, self, "test_win32", "crypt", NULL) == 1);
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
  test_files();
  test_sockets();
  test_ipc(argv[0]);
  test_unsupported(argv[0]);
  test_others();
  printf("win32: %d failures\n", failures);
  return failures != 0;
}
