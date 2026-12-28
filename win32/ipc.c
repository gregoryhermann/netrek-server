/* Unix shared memory and semaphores for Windows, see
   include/win32/compat.h

   Windows removes shared memory when the last process using it
   ends, but IPC_RMID must also free the key at once, for a new segment.
   So each key has a small control block, giving the number of the
   current segment, and the names of segments have that number in them.
   Everything is in the Local namespace: one login session, one user. */
#include <stdarg.h>
#include "internal.h"

#define KEYS 16
#define SEGMENTS 64
#define SETS 16
#define SEMS 64
#define HELD 256

/* What one process has done to one semaphore with SEM_UNDO.  It counts
   only while that process runs. */
struct held {
  DWORD pid;
  LONG sem;
  UINT64 created;               /* as process ids are used again */
  LONG volatile by;             /* zero if this entry is free */
};

/* what the processes sharing a key agree on */
struct control {
  LONG shm_serial;              /* number of the newest segment */
  LONG shm_exists;              /* zero once it is removed */
  LONG sem_serial;
  LONG sem_exists;
  LONG sem_count;
  LONG sem_value[SEMS];         /* without what is in held */
  struct held held[HELD];
};

struct key {
  key_t key;
  HANDLE mutex;
  struct control *control;
};

static struct key keys[KEYS];
static struct { struct key *key; LONG serial; HANDLE map; } segments[SEGMENTS];
static struct {
  struct key *key;
  LONG serial;
  int count;
  HANDLE changed[SEMS];         /* events, set when a value rises */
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

/* The server uses these as locks, with SEM_UNDO so that a process which
   dies does not keep its locks.  Windows would not release a semaphore of
   its own then.  So the values are in the control block, and what each
   process holds is kept apart from the rest: its part is taken or given up
   by writing one number, and is ignored once the process has ended.  That
   is right wherever the process was when it was killed. */

/* waiting processes look this often if another has died, in milliseconds */
#define LOOK 20

static UINT64 created_at(HANDLE process)
{
  FILETIME created, a, b, c;

  if (!GetProcessTimes(process, &created, &a, &b, &c)) return 0;
  return (UINT64) created.dwHighDateTime << 32 | created.dwLowDateTime;
}

static int is_running(const struct held *held)
{
  HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                               0, held->pid);
  int running;

  if (process == NULL) return GetLastError() == ERROR_ACCESS_DENIED;
  running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT
    && created_at(process) == held->created;
  CloseHandle(process);
  return running;
}

/* give up what processes that have ended held; the key must be locked */
static void drop_ended(struct control *control)
{
  int i;

  for (i = 0; i < HELD; i++)
    if (control->held[i].by != 0 && !is_running(&control->held[i]))
      control->held[i].by = 0;
}

static LONG value_of(const struct control *control, int sem)
{
  LONG value = control->sem_value[sem];
  int i;

  for (i = 0; i < HELD; i++)
    if (control->held[i].by != 0 && control->held[i].sem == sem)
      value += control->held[i].by;
  return value;
}

/* our entry for a semaphore, or a free one, or NULL */
static struct held *held_for(struct control *control, int sem)
{
  static UINT64 created;
  struct held *held, *spare = NULL;
  DWORD pid = GetCurrentProcessId();
  int i;

  if (created == 0) created = created_at(GetCurrentProcess());
  for (i = 0; i < HELD; i++) {
    held = &control->held[i];
    if (held->by == 0) {
      if (spare == NULL) spare = held;
    } else if (held->pid == pid && held->sem == sem
               && held->created == created) {
      return held;
    }
  }
  if (spare != NULL) {
    spare->pid = pid;
    spare->sem = sem;
    spare->created = created;
  }
  return spare;
}

int semget(key_t number, int count, int flags)
{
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
    memset(control->sem_value, 0, sizeof(control->sem_value));
    memset(control->held, 0, sizeof(control->held));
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
    sets[id].changed[i] = CreateEventA(NULL, 0, 0, name);
    if (sets[id].changed[i] == NULL) {
      win32_set_errno();
      while (i-- > 0) CloseHandle(sets[id].changed[i]);
      goto failed;
    }
  }
  sets[id].key = key;
  sets[id].serial = control->sem_serial;
  sets[id].count = control->sem_count;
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

/* Lock the key of a set, unless the set has been removed. */
static struct control *sem_lock(int id)
{
  struct control *control = sets[id].key->control;

  key_lock(sets[id].key);
  if (control->sem_exists && control->sem_serial == sets[id].serial)
    return control;
  key_unlock(sets[id].key);
  errno = EIDRM;
  return NULL;
}

/* returns 0 if done, 1 if the caller must wait, or -1 */
static int sem_try(int id, const struct sembuf *op)
{
  struct control *control = sem_lock(id);
  int sem = op->sem_num, status = 0;
  struct held *held;
  LONG value;

  if (control == NULL) return -1;
  value = value_of(control, sem) + op->sem_op;
  if (value < 0) {
    drop_ended(control);
    value = value_of(control, sem) + op->sem_op;
  }
  if (value < 0) {
    status = 1;
  } else if (op->sem_flg & SEM_UNDO) {
    held = held_for(control, sem);
    if (held != NULL) {
      held->by += op->sem_op;
    } else {
      errno = ENOSPC;
      status = -1;
    }
  } else {
    control->sem_value[sem] += op->sem_op;
  }
  /* wake one that waits, and it will wake the next */
  if (status == 0 && value > 0) SetEvent(sets[id].changed[sem]);
  key_unlock(sets[id].key);
  return status;
}

/* Only what the server uses: one operation, that adds or subtracts.

   With SEM_UNDO it is a lock, and signals are left until later.  Without,
   it can be a long wait, which a signal ends as on Unix. */
int semop(int id, struct sembuf *ops, size_t count)
{
  HANDLE handles[2];
  int status, lock;

  if (count != 1 || ops->sem_op == 0) {
    errno = EINVAL;
    return -1;
  }
  if (!sem_valid(id, ops->sem_num)) return -1;
  lock = (ops->sem_flg & SEM_UNDO) != 0;
  handles[0] = sets[id].changed[ops->sem_num];
  handles[1] = win32_waiting();
  while ((status = sem_try(id, ops)) == 1) {
    if (ops->sem_flg & IPC_NOWAIT) {
      errno = EAGAIN;
      return -1;
    }
    if (!lock && win32_deliver() > 0) {
      errno = EINTR;
      return -1;
    }
    WaitForMultipleObjects(lock ? 1 : 2, handles, 0, LOOK);
  }
  return status;
}

int semctl(int id, int number, int command, ...)
{
  union { int val; void *buf; } arg;
  struct control *control;
  va_list ap;
  int i, value = 0;

  if (!sem_valid(id, number)) return -1;
  control = sem_lock(id);
  if (control == NULL) return -1;
  switch (command) {
  case GETVAL:
    drop_ended(control);
    value = value_of(control, number);
    break;
  case SETVAL:
    va_start(ap, command);
    /* the caller passes its union by value; Windows x64 passes one of
       this size as it does a pointer */
    arg.buf = va_arg(ap, void *);
    va_end(ap);
    for (i = 0; i < HELD; i++)
      if (control->held[i].sem == number) control->held[i].by = 0;
    control->sem_value[number] = arg.val;
    if (arg.val > 0) SetEvent(sets[id].changed[number]);
    break;
  case IPC_RMID:
    control->sem_exists = 0;
    key_unlock(sets[id].key);
    for (i = 0; i < sets[id].count; i++) CloseHandle(sets[id].changed[i]);
    memset(&sets[id], 0, sizeof(sets[id]));
    return 0;
  default:
    errno = EINVAL;
    value = -1;
  }
  key_unlock(sets[id].key);
  return value;
}
