/* What the server expects of Unix, for building with MSVC.  Included
   first by the config.h that cmake/NetrekConfig.cmake makes, as
   winsock2.h must come before the LONG and U_LONG macros there. */
#ifndef WIN32_COMPAT_H
#define WIN32_COMPAT_H

/* keep out parts of windows.h whose names clash with ours, such as ERROR */
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

/* struct timeval, u_char, u_short, u_int and u_long */
#include <winsock2.h>

typedef int pid_t;

#endif
