/* Unix file functions for Windows, see include/win32/compat.h */
#include <stdarg.h>
#include <limits.h>
#include "internal.h"

void win32_set_errno(void)
{
  switch (GetLastError()) {
  case ERROR_FILE_NOT_FOUND:
  case ERROR_PATH_NOT_FOUND: errno = ENOENT; break;
  case ERROR_ACCESS_DENIED:
  case ERROR_SHARING_VIOLATION: errno = EACCES; break;
  case ERROR_ALREADY_EXISTS:
  case ERROR_FILE_EXISTS: errno = EEXIST; break;
  case ERROR_NOT_ENOUGH_MEMORY:
  case ERROR_OUTOFMEMORY: errno = ENOMEM; break;
  default: errno = EINVAL; break;
  }
}

/* Always binary, as the server's open() is used for data files, and text
   mode would change their contents. */
int win32_open(const char *name, int flags, ...)
{
  int mode = 0;

  if (flags & _O_CREAT) {
    va_list ap;
    va_start(ap, flags);
    /* Windows knows only these two permissions */
    mode = va_arg(ap, int) & (_S_IREAD | _S_IWRITE);
    va_end(ap);
  }
  if ((flags & _O_APPEND) && (flags & _O_WRONLY) && !(flags & _O_EXCL)) {
    /* The C library moves to the end and then writes, but the processes of
       a server share a log.  With only this access Windows does both at
       once, as Unix does. */
    HANDLE file = CreateFileA(name, FILE_APPEND_DATA | SYNCHRONIZE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              flags & _O_CREAT ? OPEN_ALWAYS : OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
      win32_set_errno();
      return -1;
    }
    return _open_osfhandle((intptr_t) file, _O_BINARY);
  }
  return _open(name, flags | _O_BINARY, mode);
}

/* The server asks about its programs by their names without .exe.

   netrekd compares the device and file numbers of stat() and fstat(), to see
   that a file it has open still has its name.  Windows does not remove the
   name of an open file, so the answer is always yes, but the C library gives
   the two different devices. */
int win32_stat(const char *name, struct stat *buf)
{
  char with[MAX_PATH];
  int status = stat(name, buf);

  if (status != 0) {
    snprintf(with, sizeof(with), "%s.exe", name);
    status = stat(with, buf);
  }
  buf->st_dev = 0;
  return status;
}

int win32_fstat(int fd, struct stat *buf)
{
  int status = fstat(fd, buf);

  buf->st_dev = 0;
  return status;
}

/* there is no execute permission to check */
int win32_access(const char *name, int mode)
{
  return _access(name, mode & (R_OK | W_OK));
}

/* unlike the C library's, this replaces an existing file, as on Unix */
int win32_rename(const char *from, const char *to)
{
  if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED))
    return 0;
  win32_set_errno();
  return -1;
}

int link(const char *from, const char *to)
{
  if (CreateHardLinkA(to, from, NULL)) return 0;
  win32_set_errno();
  return -1;
}

struct win32_dir {
  HANDLE find;
  WIN32_FIND_DATAA data;
  int first;
  struct dirent entry;
};

DIR *opendir(const char *name)
{
  char pattern[MAX_PATH];
  DIR *dir;
  int len = snprintf(pattern, sizeof(pattern), "%s/*", name);

  if (len < 0 || len >= (int) sizeof(pattern)) {
    errno = ENAMETOOLONG;
    return NULL;
  }
  dir = calloc(1, sizeof(*dir));
  if (dir == NULL) return NULL;
  dir->find = FindFirstFileA(pattern, &dir->data);
  if (dir->find == INVALID_HANDLE_VALUE) {
    win32_set_errno();
    free(dir);
    return NULL;
  }
  dir->first = 1;
  return dir;
}

struct dirent *readdir(DIR *dir)
{
  if (!dir->first && !FindNextFileA(dir->find, &dir->data)) return NULL;
  dir->first = 0;
  snprintf(dir->entry.d_name, sizeof(dir->entry.d_name), "%s",
           dir->data.cFileName);
  return &dir->entry;
}

int closedir(DIR *dir)
{
  FindClose(dir->find);
  free(dir);
  return 0;
}

/* Locks on Windows stop others from reading what is locked, so lock a
   byte far beyond the end of the file. */
int flock(int fd, int operation)
{
  HANDLE file = (HANDLE) _get_osfhandle(fd);
  OVERLAPPED at = {0};
  DWORD flags = 0;

  if (file == INVALID_HANDLE_VALUE) return -1;
  at.OffsetHigh = 0x7fffffff;
  if (operation & LOCK_UN) {
    if (UnlockFileEx(file, 0, 1, 0, &at)) return 0;
    win32_set_errno();
    return -1;
  }
  if (operation & LOCK_EX) flags |= LOCKFILE_EXCLUSIVE_LOCK;
  if (operation & LOCK_NB) flags |= LOCKFILE_FAIL_IMMEDIATELY;
  if (LockFileEx(file, flags, 0, 1, 0, &at)) return 0;
  if (GetLastError() == ERROR_LOCK_VIOLATION) errno = EWOULDBLOCK;
  else win32_set_errno();
  return -1;
}

int ftruncate(int fd, long size)
{
  errno_t error = _chsize_s(fd, size);
  if (error == 0) return 0;
  errno = error;
  return -1;
}

int fsync(int fd)
{
  return _commit(fd);
}

/* as on Unix, these leave the file position as it was */
ssize_t pread(int fd, void *buf, size_t size, long offset)
{
  long old = _lseek(fd, 0, SEEK_CUR);
  int n;

  if (old < 0 || _lseek(fd, offset, SEEK_SET) < 0) return -1;
  n = _read(fd, buf, (unsigned) size);
  _lseek(fd, old, SEEK_SET);
  return n;
}

ssize_t pwrite(int fd, const void *buf, size_t size, long offset)
{
  long old = _lseek(fd, 0, SEEK_CUR);
  int n;

  if (old < 0 || _lseek(fd, offset, SEEK_SET) < 0) return -1;
  n = _write(fd, buf, (unsigned) size);
  _lseek(fd, old, SEEK_SET);
  return n;
}

ssize_t getline(char **line, size_t *size, FILE *file)
{
  size_t used = 0;
  int c;

  while ((c = getc(file)) != EOF) {
    if (*line == NULL || used + 2 > *size) {
      size_t bigger = *line == NULL || *size < 64 ? 128 : *size * 2;
      char *new = realloc(*line, bigger);
      if (new == NULL) return -1;
      *line = new;
      *size = bigger;
    }
    (*line)[used++] = (char) c;
    if (c == '\n') break;
  }
  if (used == 0) return -1;
  (*line)[used] = '\0';
  return (ssize_t) used;
}

/* the C library treats line buffering as full buffering, so use none */
int win32_setvbuf(FILE *file, char *buf, int mode, size_t size)
{
  return setvbuf(file, buf, mode == _IOLBF ? _IONBF : mode, size);
}

void setlinebuf(FILE *file)
{
  setvbuf(file, NULL, _IONBF, 0);
}

int setenv(const char *name, const char *value, int overwrite)
{
  errno_t error;

  if (!overwrite && getenv(name) != NULL) return 0;
  error = _putenv_s(name, value);
  if (error == 0) return 0;
  errno = error;
  return -1;
}

char *strcasestr(const char *text, const char *find)
{
  size_t len = strlen(find);

  for (; ; text++) {
    if (_strnicmp(text, find, len) == 0) return (char *) text;
    if (*text == '\0') return NULL;
  }
}
