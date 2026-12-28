/* Unix shared memory and semaphores for Windows, see
   include/win32/compat.h

   Windows removes a segment or semaphore when the last process using it
   ends, but IPC_RMID must also free the key at once, for a new segment.
   So each key has a small control block, giving the number of the
   current segment, and the names of segments have that number in them.
   Everything is in the Local namespace: one login session, one user. */
#include <stdarg.h>
#include <limits.h>
#include "internal.h"

/* what the processes sharing a key agree on */
struct control {
  LONG shm_serial;              /* number of the newest segment */
  LONG shm_exists;              /* zero once it is removed */
  LONG sem_serial;
  LONG sem_exists;
  LONG sem_count;
};

struct key {
  key_t key;
  HANDLE mutex;
  struct control *control;
};

#define KEYS 16
#define SEGMENTS 64
#define SETS 16
#define SEMS 64

static struct key keys[KEYS];
static struct { struct key *key; LONG serial; HANDLE map; } segments[SEGMENTS];
static struct {
  struct key *key;
  LONG serial;
  int count;
  HANDLE sem[SEMS];
  int undo[SEMS];               /* to add when this process exits */
} sets[SETS];

/* find or make the control block of a key */
static struct key *key_open(key_t key)
{
  char name[64];
  HANDLE map;
  int i;

  for (i = 0; i < KEYS && keys[i].control != NULL; i++)
    if (keys[i].key == key) return &keys[i];
  if (i == KEYS) {
    errno = ENOSPC;
    return NULL;
  }
  snprintf(name, sizeof(name), "Local\\netrek-%d-mutex", key);
  keys[i].mutex = CreateMutexA(NULL, 0, name);
  if (keys[i].mutex == NULL) goto failed;
  snprintf(name, sizeof(name), "Local\\netrek-%d-control", key);
  /* new memory is zero */
  map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                           sizeof(struct control), name);
  if (map == NULL) goto failed;
  keys[i].control = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0,
                                  sizeof(struct control));
  if (keys[i].control == NULL) {
    win32_set_errno();
    CloseHandle(map);
    CloseHandle(keys[i].mutex);
    return NULL;
  }
  keys[i].key = key;            /* map stays open, or its name would go */
  return &keys[i];

failed:
  win32_set_errno();
  if (keys[i].mutex != NULL) CloseHandle(keys[i].mutex);
  return NULL;
}

static void key_lock(struct key *key)
{
  WaitForSingleObject(key->mutex, INFINITE);
}

static void key_unlock(struct key *key)
{
  ReleaseMutex(key->mutex);
}

/* ---- shared memory */

static int shm_open_locked(struct key *key, size_t size, int flags)
{
  struct control *control = key->control;
  char name[64];
  HANDLE map = NULL;
  int id;

  if (control->shm_exists) {
    for (id = 0; id < SEGMENTS; id++)
      if (segments[id].key == key && segments[id].serial == control->shm_serial)
        break;
    if (id == SEGMENTS) {
      snprintf(name, sizeof(name), "Local\\netrek-%d-shm-%ld", key->key,
               control->shm_serial);
      map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, 0, name);
      /* it goes when every process using it has ended */
      if (map == NULL) control->shm_exists = 0;
    }
  }
  if (control->shm_exists) {
    if ((flags & IPC_CREAT) && (flags & IPC_EXCL)) {
      if (map != NULL) CloseHandle(map);
      errno = EEXIST;
      return -1;
    }
    if (map == NULL) return id;
  } else {
    if (!(flags & IPC_CREAT)) {
      errno = ENOENT;
      return -1;
    }
    snprintf(name, sizeof(name), "Local\\netrek-%d-shm-%ld", key->key,
             control->shm_serial + 1);
    map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                             (DWORD) ((unsigned long long) size >> 32),
                             (DWORD) size, name);
    if (map == NULL) {
      win32_set_errno();
      return -1;
    }
    control->shm_serial++;
    control->shm_exists = 1;
  }
  for (id = 0; id < SEGMENTS; id++)
    if (segments[id].key == NULL) {
      segments[id].key = key;
      segments[id].serial = control->shm_serial;
      segments[id].map = map;
      return id;
    }
  CloseHandle(map);
  errno = ENOSPC;
  return -1;
}

int shmget(key_t number, size_t size, int flags)
{
  struct key *key = key_open(number);
  int id;

  if (key == NULL) return -1;
  key_lock(key);
  id = shm_open_locked(key, size, flags);
  key_unlock(key);
  return id;
}

static int shm_valid(int id)
{
  if (id >= 0 && id < SEGMENTS && segments[id].key != NULL) return 1;
  errno = EINVAL;
  return 0;
}

void *shmat(int id, const void *addr, int flags)
{
  void *view;

  (void) addr;
  (void) flags;
  if (!shm_valid(id)) return (void *) -1;
  view = MapViewOfFile(segments[id].map, FILE_MAP_ALL_ACCESS, 0, 0, 0);
  if (view != NULL) return view;
  win32_set_errno();
  return (void *) -1;
}

int shmdt(const void *addr)
{
  if (UnmapViewOfFile(addr)) return 0;
  errno = EINVAL;
  return -1;
}

int shmctl(int id, int command, struct shmid_ds *buf)
{
  struct key *key;

  if (!shm_valid(id)) return -1;
  key = segments[id].key;
  switch (command) {
  case IPC_RMID:
    key_lock(key);
    if (key->control->shm_serial == segments[id].serial)
      key->control->shm_exists = 0;
    key_unlock(key);
    CloseHandle(segments[id].map);
    memset(&segments[id], 0, sizeof(segments[id]));
    return 0;
  case IPC_STAT:
    memset(buf, 0, sizeof(*buf));
    return 0;
  case IPC_SET:
    /* The server sets this to allow only its own user, and that is how
       Windows makes it: the user, administrators and the system. */
    return 0;
  }
  errno = EINVAL;
  return -1;
}

/* ---- semaphores */

/* a process that is killed does not get here, unlike SEM_UNDO on Unix */
static void undo_all(void)
{
  int id, i;

  for (id = 0; id < SETS; id++)
    for (i = 0; i < sets[id].count; i++)
      if (sets[id].undo[i] > 0)
        ReleaseSemaphore(sets[id].sem[i], sets[id].undo[i], NULL);
}

int semget(key_t number, int count, int flags)
{
  static int registered;
  struct key *key = key_open(number);
  struct control *control;
  char name[64];
  int id, i;

  if (key == NULL) return -1;
  if (count < 0 || count > SEMS) {
    errno = EINVAL;
    return -1;
  }
  control = key->control;
  key_lock(key);
  if (!control->sem_exists) {
    if (!(flags & IPC_CREAT)) {
      errno = ENOENT;
      goto failed;
    }
    control->sem_serial++;
    control->sem_count = count;
    control->sem_exists = 1;
  } else if ((flags & IPC_CREAT) && (flags & IPC_EXCL)) {
    errno = EEXIST;
    goto failed;
  }
  if (count > control->sem_count) {
    errno = EINVAL;
    goto failed;
  }
  for (id = 0; id < SETS; id++)
    if (sets[id].key == key && sets[id].serial == control->sem_serial)
      goto done;
  for (id = 0; id < SETS; id++)
    if (sets[id].key == NULL) break;
  if (id == SETS) {
    errno = ENOSPC;
    goto failed;
  }
  for (i = 0; i < control->sem_count; i++) {
    snprintf(name, sizeof(name), "Local\\netrek-%d-sem-%ld-%d", key->key,
             control->sem_serial, i);
    sets[id].sem[i] = CreateSemaphoreA(NULL, 0, LONG_MAX, name);
    if (sets[id].sem[i] == NULL) {
      win32_set_errno();
      while (i-- > 0) CloseHandle(sets[id].sem[i]);
      goto failed;
    }
    sets[id].undo[i] = 0;
  }
  sets[id].key = key;
  sets[id].serial = control->sem_serial;
  sets[id].count = control->sem_count;
  if (!registered) {
    registered = 1;
    atexit(undo_all);
  }
done:
  key_unlock(key);
  return id;

failed:
  key_unlock(key);
  return -1;
}

static int sem_valid(int id, int number)
{
  if (id >= 0 && id < SETS && sets[id].key != NULL
      && number >= 0 && number < sets[id].count)
    return 1;
  errno = EINVAL;
  return 0;
}

/* only what the server uses: one operation, of plus or minus one */
int semop(int id, struct sembuf *ops, size_t count)
{
  HANDLE sem;
  DWORD timeout;

  if (count != 1 || (ops->sem_op != 1 && ops->sem_op != -1)) {
    errno = EINVAL;
    return -1;
  }
  if (!sem_valid(id, ops->sem_num)) return -1;
  sem = sets[id].sem[ops->sem_num];
  if (ops->sem_op == 1) {
    if (!ReleaseSemaphore(sem, 1, NULL)) {
      errno = ERANGE;
      return -1;
    }
  } else {
    timeout = ops->sem_flg & IPC_NOWAIT ? 0 : INFINITE;
    switch (WaitForSingleObject(sem, timeout)) {
    case WAIT_OBJECT_0: break;
    case WAIT_TIMEOUT: errno = EAGAIN; return -1;
    default: errno = EINVAL; return -1;
    }
  }
  if (ops->sem_flg & SEM_UNDO) sets[id].undo[ops->sem_num] -= ops->sem_op;
  return 0;
}

int semctl(int id, int number, int command, ...)
{
  union { int val; void *buf; } arg;
  LONG value;
  va_list ap;
  int i;

  if (!sem_valid(id, number)) return -1;
  switch (command) {
  case GETVAL:
    /* the value is given only on a release, so take one if there is one */
    if (WaitForSingleObject(sets[id].sem[number], 0) != WAIT_OBJECT_0)
      return 0;
    ReleaseSemaphore(sets[id].sem[number], 1, &value);
    return value + 1;
  case SETVAL:
    va_start(ap, command);
    /* the caller passes its union by value; Windows x64 passes one of
       this size as it does a pointer */
    arg.buf = va_arg(ap, void *);
    va_end(ap);
    while (WaitForSingleObject(sets[id].sem[number], 0) == WAIT_OBJECT_0) ;
    if (arg.val > 0) ReleaseSemaphore(sets[id].sem[number], arg.val, NULL);
    return 0;
  case IPC_RMID:
    key_lock(sets[id].key);
    if (sets[id].key->control->sem_serial == sets[id].serial)
      sets[id].key->control->sem_exists = 0;
    key_unlock(sets[id].key);
    for (i = 0; i < sets[id].count; i++) CloseHandle(sets[id].sem[i]);
    memset(&sets[id], 0, sizeof(sets[id]));
    return 0;
  }
  errno = EINVAL;
  return -1;
}
