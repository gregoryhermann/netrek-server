#ifndef SHMATOMIC_H
#define SHMATOMIC_H

/* Ordered access to the shared memory segment, which the daemon, the
   ntserv processes and the robots use at the same time when there is
   more than one CPU.  See TEST_RESULTS_SHM_STRESS.md.

   A writer fills in an entry, then publishes it with store_release(),
   such as by moving a queue index to it.  A reader that sees the
   published value with load_acquire() also sees the entry complete.
   Neither costs an instruction on x86, but each stops the compiler
   from moving other accesses across it. */

#if !defined(_MSC_VER) && !defined(SHMATOMIC_USE_INTERLOCKED)

#define load_acquire(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define store_release(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)

/* A count changed by more than one process, such as p_ntorp or p_fuel,
   must be changed in one indivisible step, or one change may undo another. */

#define atomic_inc(p) __atomic_add_fetch((p), 1, __ATOMIC_RELAXED)
#define atomic_dec(p) __atomic_sub_fetch((p), 1, __ATOMIC_RELAXED)
#define atomic_add(p, v) __atomic_add_fetch((p), (v), __ATOMIC_RELAXED)
#define atomic_sub(p, v) __atomic_sub_fetch((p), (v), __ATOMIC_RELAXED)
#define atomic_exchange(p, v) __atomic_exchange_n((p), (v), __ATOMIC_ACQ_REL)

/* The same for flags changed by more than one process, such as
   p_flags: set, clear or toggle bits in one indivisible step. */

#define atomic_or(p, v) __atomic_or_fetch((p), (v), __ATOMIC_RELAXED)
#define atomic_and(p, v) __atomic_and_fetch((p), (v), __ATOMIC_RELAXED)
#define atomic_xor(p, v) __atomic_xor_fetch((p), (v), __ATOMIC_RELAXED)

/* Change *p from old to new in one indivisible step, as a release
   store, if *p is old, and return true; otherwise leave it and return
   false.  Use it where a test and a change of state must not be
   separated, such as detonating a torpedo that is still moving. */

static inline int compare_and_swap(int *p, int old, int new)
{
  return __atomic_compare_exchange_n(p, &old, new, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

#else /* MSVC */

#include <stddef.h>

/* MSVC has no __atomic builtins, so use the Interlocked intrinsics.
   They are full barriers, so at least as strong as is asked for above.
   They act on a 32-bit long, so SHM32() stops the build if a field of
   any other size is passed. */

#ifdef _MSC_VER
#include <intrin.h>
typedef long shm32_t;
#else /* for testing this branch with clang -fms-extensions */
typedef int shm32_t;
#endif

#define SHM32(p) \
  ((volatile shm32_t *) (p) + 0 * sizeof(char[sizeof(*(p)) == 4 ? 1 : -1]))
#define SHM32_RESULT(p, x) ((__typeof__(*(p))) (x))

#define load_acquire(p) SHM32_RESULT(p, _InterlockedOr(SHM32(p), 0))
#define store_release(p, v) \
  ((void) _InterlockedExchange(SHM32(p), (shm32_t) (v)))

#define atomic_add(p, v) shm_add(p, (shm32_t) (v))
#define atomic_sub(p, v) shm_add(p, -(shm32_t) (v))
/* the torpedo counts are short, so these two also take 16-bit fields */
#define atomic_inc(p) shm_step(p, 1)
#define atomic_dec(p) shm_step(p, -1)
#define shm_step(p, v) SHM32_RESULT(p, shm_step_fetch((volatile char *) (p) \
  + 0 * sizeof(char[sizeof(*(p)) == 2 || sizeof(*(p)) == 4 ? 1 : -1]), \
  (v), sizeof(*(p))))
#define shm_add(p, v) SHM32_RESULT(p, shm_add_fetch(SHM32(p), (v)))
#define atomic_exchange(p, v) \
  SHM32_RESULT(p, _InterlockedExchange(SHM32(p), (shm32_t) (v)))

#define atomic_or(p, v) SHM32_RESULT(p, shm_or_fetch(SHM32(p), (shm32_t) (v)))
#define atomic_and(p, v) SHM32_RESULT(p, shm_and_fetch(SHM32(p), (shm32_t) (v)))
#define atomic_xor(p, v) SHM32_RESULT(p, shm_xor_fetch(SHM32(p), (shm32_t) (v)))

/* these return the new value, but the intrinsics return the old one */
static __inline shm32_t shm_add_fetch(volatile shm32_t *p, shm32_t v)
{
  return (shm32_t) ((unsigned) _InterlockedExchangeAdd(p, v) + (unsigned) v);
}

static __inline int shm_step_fetch(volatile void *p, int v, size_t size)
{
  if (size == 2)
    return (short) (_InterlockedExchangeAdd16((volatile short *) p, (short) v) + v);
  return (int) shm_add_fetch((volatile shm32_t *) p, v);
}

static __inline shm32_t shm_or_fetch(volatile shm32_t *p, shm32_t v)
{
  return _InterlockedOr(p, v) | v;
}

static __inline shm32_t shm_and_fetch(volatile shm32_t *p, shm32_t v)
{
  return _InterlockedAnd(p, v) & v;
}

static __inline shm32_t shm_xor_fetch(volatile shm32_t *p, shm32_t v)
{
  return _InterlockedXor(p, v) ^ v;
}

static __inline int compare_and_swap(int *p, int old, int new)
{
  return _InterlockedCompareExchange((volatile shm32_t *) p, new, old) == old;
}

#endif

#endif /* SHMATOMIC_H */
