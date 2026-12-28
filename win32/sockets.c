/* Unix sockets for Windows, see include/win32/compat.h

   The server treats a socket as a small file descriptor.  Each socket
   here has a descriptor of the C library, opened on the null device to
   reserve its number, and a table gives the socket behind it. */
#include <stdarg.h>
#include <limits.h>
#include "internal.h"

#define FDS 8192                /* the most that the C library allows */

static struct { SOCKET socket; int used; } sockets[FDS];
static char cloexec[FDS];       /* also for files */

SOCKET win32_socket_of(int fd)
{
  if (fd < 0 || fd >= FDS || !sockets[fd].used) return INVALID_SOCKET;
  return sockets[fd].socket;
}

/* the errno for a Winsock error */
static int error_of(int error)
{
  switch (error) {
  case 0: return 0;
  case WSAEINTR: return EINTR;
  case WSAEBADF: return EBADF;
  case WSAEACCES: return EACCES;
  case WSAEFAULT: return EFAULT;
  case WSAEINVAL: return EINVAL;
  case WSAEMFILE: return EMFILE;
  case WSAEWOULDBLOCK: return EWOULDBLOCK;
  case WSAEINPROGRESS: return EINPROGRESS;
  case WSAEALREADY: return EALREADY;
  case WSAENOTSOCK: return ENOTSOCK;
  case WSAEDESTADDRREQ: return EDESTADDRREQ;
  case WSAEMSGSIZE: return EMSGSIZE;
  case WSAEPROTOTYPE: return EPROTOTYPE;
  case WSAENOPROTOOPT: return ENOPROTOOPT;
  case WSAEPROTONOSUPPORT: return EPROTONOSUPPORT;
  case WSAEOPNOTSUPP: return EOPNOTSUPP;
  case WSAEAFNOSUPPORT: return EAFNOSUPPORT;
  case WSAEADDRINUSE: return EADDRINUSE;
  case WSAEADDRNOTAVAIL: return EADDRNOTAVAIL;
  case WSAENETDOWN: return ENETDOWN;
  case WSAENETUNREACH: return ENETUNREACH;
  case WSAENETRESET: return ENETRESET;
  case WSAECONNABORTED: return ECONNABORTED;
  case WSAECONNRESET: return ECONNRESET;
  case WSAENOBUFS: return ENOBUFS;
  case WSAEISCONN: return EISCONN;
  case WSAENOTCONN: return ENOTCONN;
  case WSAESHUTDOWN: return EPIPE;
  case WSAETIMEDOUT: return ETIMEDOUT;
  case WSAECONNREFUSED: return ECONNREFUSED;
  case WSAEHOSTUNREACH: return EHOSTUNREACH;
  default: return EIO;
  }
}

/* pass on a result, setting errno if it is a failure */
static int result(int value)
{
  if (value == SOCKET_ERROR) errno = error_of(WSAGetLastError());
  return value;
}

/* Windows resets the connections of a process that ends without closing
   them, and what it sent last can be lost.  Unix closes them. */
static void close_all(void)
{
  int fd;

  for (fd = 0; fd < FDS; fd++)
    if (sockets[fd].used) closesocket(sockets[fd].socket);
}

static int start(void)
{
  static int started;
  WSADATA data;
  int error;

  if (started) return 0;
  error = WSAStartup(MAKEWORD(2, 2), &data);
  if (error != 0) {
    fprintf(stderr, "WSAStartup: error %d\n", error);
    errno = ENETDOWN;
    return -1;
  }
  started = 1;
  atexit(close_all);
  return 0;
}

/* give a socket a descriptor */
static int descriptor(SOCKET s)
{
  int fd;

  if (s == INVALID_SOCKET) return result(SOCKET_ERROR);
  fd = _open("NUL", _O_RDWR | _O_BINARY | _O_NOINHERIT);
  if (fd < 0 || fd >= FDS) {
    if (fd >= 0) _close(fd);
    closesocket(s);
    errno = EMFILE;
    return -1;
  }
  /* only win32_spawn() decides what a program is given */
  SetHandleInformation((HANDLE) s, HANDLE_FLAG_INHERIT, 0);
  sockets[fd].socket = s;
  sockets[fd].used = 1;
  return fd;
}

static SOCKET checked(int fd)
{
  SOCKET s = win32_socket_of(fd);
  /* Winsock then gives the error WSAENOTSOCK, if it has been started */
  if (s == INVALID_SOCKET) start();
  return s;
}

static int size_of(size_t size)
{
  return size > INT_MAX ? INT_MAX : (int) size;
}

/* A datagram that was refused is ECONNREFUSED on Unix, but here it is
   the error of a connection that was reset. */
static int received(SOCKET s, int value)
{
  if (result(value) == SOCKET_ERROR && errno == ECONNRESET) {
    int type = 0, len = sizeof(type);
    if (getsockopt(s, SOL_SOCKET, SO_TYPE, (char *) &type, &len) == 0
        && type == SOCK_DGRAM)
      errno = ECONNREFUSED;
  }
  return value;
}

int win32_socket(int family, int type, int protocol)
{
  if (start() < 0) return -1;
  return descriptor(socket(family, type, protocol));
}

int win32_accept(int fd, struct sockaddr *addr, socklen_t *len)
{
  return descriptor(accept(checked(fd), addr, len));
}

int win32_bind(int fd, const struct sockaddr *addr, socklen_t len)
{
  return result(bind(checked(fd), addr, len));
}

int win32_connect(int fd, const struct sockaddr *addr, socklen_t len)
{
  if (result(connect(checked(fd), addr, len)) == 0) return 0;
  if (errno == EWOULDBLOCK) errno = EINPROGRESS;
  return -1;
}

int win32_listen(int fd, int backlog)
{
  return result(listen(checked(fd), backlog));
}

int win32_shutdown(int fd, int how)
{
  return result(shutdown(checked(fd), how));
}

int win32_getsockname(int fd, struct sockaddr *addr, socklen_t *len)
{
  return result(getsockname(checked(fd), addr, len));
}

int win32_getpeername(int fd, struct sockaddr *addr, socklen_t *len)
{
  return result(getpeername(checked(fd), addr, len));
}

int win32_getsockopt(int fd, int level, int name, void *val, socklen_t *len)
{
  int value = result(getsockopt(checked(fd), level, name, val, len));
  if (value == 0 && level == SOL_SOCKET && name == SO_ERROR)
    *(int *) val = error_of(*(int *) val);
  return value;
}

int win32_setsockopt(int fd, int level, int name, const void *val,
                     socklen_t len)
{
  /* On Windows SO_REUSEADDR lets another program take a port that is in
     use.  What it does on Unix is always so, but ask for the port to be
     ours alone. */
  if (level == SOL_SOCKET && name == SO_REUSEADDR)
    name = SO_EXCLUSIVEADDRUSE;
  return result(setsockopt(checked(fd), level, name, val, len));
}

int win32_recv(int fd, void *buf, size_t size, int flags)
{
  SOCKET s = checked(fd);
  return received(s, recv(s, buf, size_of(size), flags));
}

int win32_recvfrom(int fd, void *buf, size_t size, int flags,
                   struct sockaddr *addr, socklen_t *len)
{
  SOCKET s = checked(fd);
  return received(s, recvfrom(s, buf, size_of(size), flags, addr, len));
}

int win32_send(int fd, const void *buf, size_t size, int flags)
{
  return result(send(checked(fd), buf, size_of(size), flags));
}

int win32_sendto(int fd, const void *buf, size_t size, int flags,
                 const struct sockaddr *addr, socklen_t len)
{
  return result(sendto(checked(fd), buf, size_of(size), flags, addr, len));
}

int win32_read(int fd, void *buf, size_t size)
{
  if (win32_socket_of(fd) != INVALID_SOCKET)
    return win32_recv(fd, buf, size, 0);
  return _read(fd, buf, size_of(size));
}

int win32_write(int fd, const void *buf, size_t size)
{
  if (win32_socket_of(fd) != INVALID_SOCKET)
    return win32_send(fd, buf, size, 0);
  return _write(fd, buf, size_of(size));
}

int win32_close(int fd)
{
  SOCKET s = win32_socket_of(fd);
  int value = 0;

  if (fd >= 0 && fd < FDS) cloexec[fd] = 0;
  if (s != INVALID_SOCKET) {
    sockets[fd].used = 0;
    value = result(closesocket(s));
  }
  if (_close(fd) < 0) return -1;
  return value;
}

int win32_cloexec(int fd)
{
  return cloexec[fd];
}

/* another handle for the same socket */
static SOCKET copy_of(SOCKET s)
{
  WSAPROTOCOL_INFOW info;

  if (WSADuplicateSocketW(s, GetCurrentProcessId(), &info) != 0)
    return INVALID_SOCKET;
  return WSASocketW(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO,
                    FROM_PROTOCOL_INFO, &info, 0,
                    WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
}

SOCKET win32_socket_copy(SOCKET s)
{
  SOCKET copy = copy_of(s);

  if (copy != INVALID_SOCKET)
    SetHandleInformation((HANDLE) copy, HANDLE_FLAG_INHERIT,
                         HANDLE_FLAG_INHERIT);
  return copy;
}

/* the descriptor is open on the null device already */
void win32_socket_adopt(int fd, SOCKET s)
{
  if (start() < 0) return;
  SetHandleInformation((HANDLE) s, HANDLE_FLAG_INHERIT, 0);
  sockets[fd].socket = s;
  sockets[fd].used = 1;
}

SOCKET win32_socket_loop(void)
{
  struct sockaddr_in addr = {0};
  int len = sizeof(addr);
  u_long nonblock = 1;
  SOCKET s;

  if (start() < 0) return INVALID_SOCKET;
  s = WSASocketW(AF_INET, SOCK_DGRAM, 0, NULL, 0,
                 WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (s != INVALID_SOCKET
      && bind(s, (struct sockaddr *) &addr, len) == 0
      && getsockname(s, (struct sockaddr *) &addr, &len) == 0
      && connect(s, (struct sockaddr *) &addr, len) == 0
      && ioctlsocket(s, FIONBIO, &nonblock) == 0)
    return s;
  fprintf(stderr, "cannot make a socket for signals: error %d\n",
          WSAGetLastError());
  exit(1);
}

int win32_dup2(int from, int to)
{
  SOCKET s = win32_socket_of(from), old = win32_socket_of(to);
  SOCKET copy = INVALID_SOCKET;

  if (from == to) return to;
  if (to >= FDS) {
    errno = EBADF;
    return -1;
  }
  if (s != INVALID_SOCKET) {
    copy = copy_of(s);
    if (copy == INVALID_SOCKET) return result(SOCKET_ERROR);
  }
  if (_dup2(from, to) < 0) {
    if (copy != INVALID_SOCKET) closesocket(copy);
    return -1;
  }
  if (old != INVALID_SOCKET) closesocket(old);
  sockets[to].socket = copy;
  sockets[to].used = copy != INVALID_SOCKET;
  cloexec[to] = 0;
  return to;
}

FILE *win32_fdopen(int fd, const char *mode)
{
  if (win32_socket_of(fd) != INVALID_SOCKET) {
    win32_unsupported("fdopen of a socket");
    return NULL;
  }
  return _fdopen(fd, mode);
}

/* copy a set of descriptors to a set of sockets, returns 0 for success */
static int to_sockets(const fd_set *fds, fd_set *out)
{
  unsigned int i;

  FD_ZERO(out);
  if (fds == NULL) return 0;
  for (i = 0; i < fds->fd_count; i++) {
    SOCKET s = win32_socket_of((int) fds->fd_array[i]);
    if (s == INVALID_SOCKET) {
      errno = ENOTSOCK;         /* Windows can wait only for sockets */
      return -1;
    }
    FD_SET(s, out);
  }
  return 0;
}

/* keep only the descriptors whose sockets are ready */
static void to_descriptors(fd_set *fds, fd_set *ready)
{
  unsigned int i, kept = 0;

  if (fds == NULL) return;
  for (i = 0; i < fds->fd_count; i++)
    if (FD_ISSET(win32_socket_of((int) fds->fd_array[i]), ready))
      fds->fd_array[kept++] = fds->fd_array[i];
  fds->fd_count = kept;
}

/* Also runs the handlers of signals that arrive, and then fails with EINTR
   unless a descriptor is ready.  Signals that came before the call count
   too, as the caller has not seen their effect yet. */
int win32_select(int nfds, fd_set *r, fd_set *w, fd_set *e,
                 const struct timeval *timeout)
{
  fd_set rs, ws, es;
  struct timeval left = { 0, 0 };
  LONGLONG wait = 0, end = 0;
  SOCKET wake;
  unsigned int i;
  int value, ran;

  (void) nfds;                  /* not needed on Windows */
  if (timeout != NULL) {
    wait = timeout->tv_sec * 10000000LL + timeout->tv_usec * 10LL;
    end = win32_clock() + wait;
  }
  if ((r == NULL || r->fd_count == 0) && (w == NULL || w->fd_count == 0)
      && (e == NULL || e->fd_count == 0)) {
    /* only a delay, which Winsock refuses */
    if (timeout == NULL) return pause();
    if (!win32_nap(wait)) return 0;
    errno = EINTR;
    return -1;
  }
  wake = win32_wake();
  ran = win32_deliver();
  for (;;) {
    if (to_sockets(r, &rs) < 0 || to_sockets(w, &ws) < 0
        || to_sockets(e, &es) < 0)
      return -1;
    /* a connection that fails is writable on Unix, but an exception here */
    if (e == NULL) es = ws;
    if (wake != INVALID_SOCKET) FD_SET(wake, &rs);
    if (timeout != NULL && !ran) {
      wait = end - win32_clock();
      if (wait < 0) wait = 0;
      left.tv_sec = (long) (wait / 10000000);
      left.tv_usec = (long) (wait % 10000000 / 10);
    }
    if (result(select(0, &rs, &ws, &es,
                      timeout != NULL || ran ? &left : NULL)) < 0)
      return -1;
    if (wake != INVALID_SOCKET && FD_ISSET(wake, &rs)) {
      FD_CLR(wake, &rs);
      ran += win32_deliver();
    }
    if (e == NULL)
      for (i = 0; i < es.fd_count; i++) FD_SET(es.fd_array[i], &ws);
    value = rs.fd_count + ws.fd_count + (e == NULL ? 0 : es.fd_count);
    if (value == 0 && ran && (timeout == NULL || end - win32_clock() > 0)) {
      errno = EINTR;
      return -1;
    }
    if (value > 0 || (timeout != NULL && end - win32_clock() <= 0)) break;
    left.tv_sec = left.tv_usec = 0;
  }
  to_descriptors(r, &rs);
  to_descriptors(w, &ws);
  to_descriptors(e, &es);
  return value;
}

struct hostent *win32_gethostbyname(const char *name)
{
  return start() < 0 ? NULL : gethostbyname(name);
}

struct hostent *win32_gethostbyaddr(const void *addr, socklen_t len, int type)
{
  return start() < 0 ? NULL : gethostbyaddr(addr, len, type);
}

int win32_gethostname(char *name, size_t size)
{
  if (start() < 0) return -1;
  return result(gethostname(name, size_of(size)));
}

int inet_aton(const char *name, struct in_addr *addr)
{
  return inet_pton(AF_INET, name, addr) == 1;
}

void herror(const char *text)
{
  fprintf(stderr, "%s: host lookup error %d\n", text, WSAGetLastError());
}

/* A pair of connected sockets, as select() works only on sockets.  They
   are on the loopback address, so nothing is open to the network. */
int pipe(int fds[2])
{
  struct sockaddr_in addr = {0}, peer, self;
  int len = sizeof(addr), peer_len = sizeof(peer), self_len = sizeof(self);
  SOCKET l, r = INVALID_SOCKET, w = INVALID_SOCKET;

  if (start() < 0) return -1;
  l = socket(AF_INET, SOCK_STREAM, 0);
  if (l == INVALID_SOCKET) return result(SOCKET_ERROR);
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(l, (struct sockaddr *) &addr, len) != 0
      || getsockname(l, (struct sockaddr *) &addr, &len) != 0
      || listen(l, 1) != 0)
    goto failed;
  w = socket(AF_INET, SOCK_STREAM, 0);
  if (w == INVALID_SOCKET
      || connect(w, (struct sockaddr *) &addr, sizeof(addr)) != 0
      || getsockname(w, (struct sockaddr *) &self, &self_len) != 0)
    goto failed;
  r = accept(l, (struct sockaddr *) &peer, &peer_len);
  if (r == INVALID_SOCKET) goto failed;
  if (peer.sin_port != self.sin_port) {
    /* some other program connected first */
    WSASetLastError(WSAECONNABORTED);
    goto failed;
  }
  closesocket(l);
  fds[0] = descriptor(r);
  if (fds[0] < 0) {
    closesocket(w);
    return -1;
  }
  fds[1] = descriptor(w);
  if (fds[1] < 0) {
    win32_close(fds[0]);
    return -1;
  }
  return 0;

failed:
  result(SOCKET_ERROR);
  closesocket(l);
  if (w != INVALID_SOCKET) closesocket(w);
  if (r != INVALID_SOCKET) closesocket(r);
  return -1;
}

int ioctl(int fd, unsigned long request, ...)
{
  va_list ap;
  int *arg;
  u_long value;
  int status;

  va_start(ap, request);
  arg = va_arg(ap, int *);
  va_end(ap);
  value = (u_long) *arg;
  status = result(ioctlsocket(checked(fd), (long) request, &value));
  if (status == 0) *arg = (int) value;
  return status;
}

int fcntl(int fd, int command, ...)
{
  SOCKET s = win32_socket_of(fd);
  va_list ap;
  int arg = 0;

  if (command == F_SETFD || command == F_SETFL) {
    va_start(ap, command);
    arg = va_arg(ap, int);
    va_end(ap);
  }
  switch (command) {
  case F_SETFD:
    if (_get_osfhandle(fd) == -1 || fd >= FDS) return -1;
    cloexec[fd] = (arg & FD_CLOEXEC) != 0;
    return 0;
  case F_GETFL:
    return 0;                   /* Winsock cannot say if it is nonblocking */
  case F_SETFL:
    if (s != INVALID_SOCKET) {
      u_long nonblock = (arg & O_NONBLOCK) != 0;
      return result(ioctlsocket(s, FIONBIO, &nonblock));
    }
    break;
  }
  errno = EINVAL;
  return -1;
}
