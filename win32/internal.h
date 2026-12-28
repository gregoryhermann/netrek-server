/* Shared by the files of this directory only. */
#ifndef WIN32_INTERNAL_H
#define WIN32_INTERNAL_H

/* the socket behind a file descriptor, or INVALID_SOCKET if it is a file */
SOCKET win32_socket_of(int fd);

/* say that a function is not ported, and set errno to ENOSYS */
void win32_unsupported(const char *name);

/* set errno from GetLastError() */
void win32_set_errno(void);

#endif
