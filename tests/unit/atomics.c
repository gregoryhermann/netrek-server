/* Check the operations of shmatomic.h, whichever compiler implements them. */
#include <stdio.h>
#include "shmatomic.h"

static int failures;
#define CHECK(x) \
  do { if (!(x)) { failures++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

enum state { IDLE, MOVING };

int main(void)
{
  int i = 5;
  unsigned int u = 0xF0u;
  enum state s = IDLE;

  CHECK(load_acquire(&i) == 5);
  store_release(&i, -7);          CHECK(i == -7);
  CHECK(atomic_inc(&i) == -6);    CHECK(i == -6);
  CHECK(atomic_dec(&i) == -7);    CHECK(i == -7);
  CHECK(atomic_add(&i, 10) == 3); CHECK(i == 3);
  CHECK(atomic_sub(&i, 5) == -2); CHECK(i == -2);
  CHECK(atomic_exchange(&i, 9) == -2); CHECK(i == 9);

  CHECK(atomic_or(&u, 0x80000001u) == 0x800000F1u);
  CHECK(atomic_and(&u, ~0x10u) == 0x800000E1u);
  CHECK(atomic_xor(&u, 0x3u) == 0x800000E2u);
  CHECK(u == 0x800000E2u);
  u = 0;
  CHECK(atomic_sub(&u, 1) == 0xFFFFFFFFu);  /* keeps the unsigned type */
  CHECK(atomic_or(&u, 0) > 0);

  {
    /* a short count must not disturb its neighbours */
    struct { short before, count, after; } c = { 11, 0, 22 };
    CHECK(atomic_dec(&c.count) == -1);
    CHECK(atomic_inc(&c.count) == 0);
    CHECK(atomic_inc(&c.count) == 1);
    CHECK(c.before == 11 && c.count == 1 && c.after == 22);
  }

  store_release(&s, MOVING);      CHECK(load_acquire(&s) == MOVING);

  i = 4;
  CHECK(!compare_and_swap(&i, 3, 8)); CHECK(i == 4);
  CHECK(compare_and_swap(&i, 4, 8));  CHECK(i == 8);

  printf("atomics: %d failures\n", failures);
  return failures != 0;
}
