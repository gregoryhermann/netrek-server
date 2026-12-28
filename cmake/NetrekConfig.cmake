# Windows only: make config.h from include/config.h.in, the template that
# configure uses, for the same game settings and file layouts.

include(CheckIncludeFile)
include(CheckFunctionExists)
include(CheckTypeSize)

set(header_checks
  math.h stdlib.h unistd.h sys/timeb.h sys/fcntl.h fcntl.h ctype.h
  machine/endian.h sys/resource.h sys/wait.h netinet/in.h sys/filio.h)
set(function_checks usleep random setstate strftime ftime)

file(READ ${PROJECT_SOURCE_DIR}/include/config.h.in config_text)

macro(netrek_define name value)
  string(REGEX REPLACE "#undef[ \t]+${name}[ \t]*\r?\n"
    "#define ${name} ${value}\n" config_text "${config_text}")
endmacro()

# Find the stand-ins too.  The results have names of their own, as
# CMakeLists.txt has looked for some of these already, without stand-ins.
set(CMAKE_REQUIRED_INCLUDES ${PROJECT_SOURCE_DIR}/include/win32)
foreach(header ${header_checks})
  string(MAKE_C_IDENTIFIER "HAVE_${header}" var)
  string(TOUPPER ${var} var)
  check_include_file(${header} NETREK_${var})
  if(NETREK_${var})
    netrek_define(${var} 1)
  endif()
endforeach()

unset(CMAKE_REQUIRED_INCLUDES)

foreach(function ${function_checks})
  string(TOUPPER "HAVE_${function}" var)
  check_function_exists(${function} ${var})
  if(${var})
    netrek_define(${var} 1)
  endif()
endforeach()

check_type_size(long SIZEOF_LONG)
netrek_define(SIZEOF_LONG ${SIZEOF_LONG})
netrek_define(NEED_SYS_TIME_H 1)
netrek_define(HAVE_USLEEP 1) # in win32/process.c

# No gdbm, so search the player database without an index.  Provisional:
# remove this line to use the index.
string(REPLACE "#define PLAYER_INDEX" "#undef PLAYER_INDEX" config_text "${config_text}")

foreach(dir BINDIR LIBDIR SYSCONFDIR LOCALSTATEDIR)
  string(REGEX REPLACE "#define[ \t]+${dir}[ \t]+[^\r\n]*\r?\n"
    "#define ${dir} \"${${dir}}\"\n" config_text "${config_text}")
endforeach()

file(CONFIGURE OUTPUT ${PROJECT_BINARY_DIR}/config.h
  CONTENT "/* made by cmake from include/config.h.in, do not edit */\n#include \"win32/compat.h\"\n${config_text}" @ONLY)
