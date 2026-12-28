#ifndef PACKED_H
#define PACKED_H

/* Packed structures, for GCC, Clang and MSVC.

   PACKED_BEGIN
   struct example {
       ...
   } PACKED_ATTR;
   PACKED_END

   GCC and Clang pack with the attribute, MSVC with the pragmas.  The
   attribute packs only the structure it is on, but the pragma also packs
   any structure defined inside it.  tests/unit/layout.c checks that this
   makes no difference to the structures we have. */

#if defined(_MSC_VER) || defined(PACKED_USE_PRAGMA)
#define PACKED_BEGIN _Pragma("pack(push, 1)")
#define PACKED_ATTR
#define PACKED_END _Pragma("pack(pop)")
#else
#define PACKED_BEGIN
#define PACKED_ATTR __attribute__((packed))
#define PACKED_END
#endif

/* The structures saved in the player database and the global file are
   packed on 64-bit hosts only, to keep the layout of the 32-bit x86
   servers that wrote the first of these files.  Windows has a 32-bit
   long even on x64, so _64BIT is not defined there. */

#if (defined(_64BIT) && (defined(__linux__) || defined(__APPLE__))) || \
    defined(_WIN64)
#define STATS_PACKED
#define STATS_PACK_BEGIN PACKED_BEGIN
#define STATS_PACKED_ATTR PACKED_ATTR
#define STATS_PACK_END PACKED_END
#else
#define STATS_PACK_BEGIN
#define STATS_PACKED_ATTR
#define STATS_PACK_END
#endif

#endif /* PACKED_H */
