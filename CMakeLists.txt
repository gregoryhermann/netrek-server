### Required cmake version
CMAKE_MINIMUM_REQUIRED(VERSION 3.21)

### Pretty colors!
SET(CMAKE_COLOR_MAKEFILE ON)

### Let me see the command line
SET (CMAKE_VERBOSE_MAKEFILE OFF)

### Debug build unless told otherwise
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# Put the include dirs which are in the source or build tree
# before all other include dirs, so the headers in the sources
# are prefered over the already installed ones
# since cmake 2.4.1
set(CMAKE_INCLUDE_DIRECTORIES_PROJECT_BEFORE ON)

project(netrek-server C)
set(VERSION "2.16")

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
OPTION(NETREK_WIN32_FULL "on Windows, try to build the whole server" OFF)
if(MSVC)
  add_compile_options(/W3 /utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN)
  # stand-ins for the Unix headers that the server includes
  include_directories(${PROJECT_SOURCE_DIR}/include/win32)
endif()

### Command line options

# cmake -DWITH_ANSI:BOOLEAN=True variable names is case sensitive!
OPTION(WITH_ANSI "enforce strict ISO C++ conforming" ON)

# cmake -DVERBOSE:BOOLEAN=True variable names is case sensitive!
OPTION(VERBOSE "show cmake command line" OFF)

# cmake -DRSA:BOOLEAN=True variable names is case sensitive!
OPTION(RSA "build with RSA components on" OFF)

# cmake -DINL:BOOLEAN=True variable names is case sensitive!
OPTION(INL "build INL server" OFF)

IF (VERBOSE)
	SET (CMAKE_VERBOSE_MAKEFILE ON)
	MESSAGE (STATUS "Show cmake command line")
ENDIF (VERBOSE)


### Our own modules
set(CMAKE_MODULE_PATH
  ${CMAKE_SOURCE_DIR}/cmake
  ${CMAKE_SOURCE_DIR}/cmake/Modules
)

### Include modules
INCLUDE (DefineInstallationPaths)
INCLUDE (CheckIncludeFile)
INCLUDE (CheckTypeSize) 
INCLUDE (CheckLibraryExists)
INCLUDE (CheckFunctionExists)
#INCLUDE (FindCurses)
#INCLUDE (FindX11)


### Platform specific stuff
IF (UNIX)
	MESSAGE (STATUS "Unix")
	IF (APPLE)
		MESSAGE (STATUS "Apple")
		# create a C static library see http://permalink.gmane.org/gmane.games.netrek.devel/2676 for details
	  	SET(CMAKE_C_CREATE_STATIC_LIBRARY
	      "<CMAKE_AR> cr <TARGET> <LINK_FLAGS> <OBJECTS> "
	      "<CMAKE_RANLIB> -c <TARGET> "
		)
	
		SET (CMAKE_C_LINK_FLAGS 
			-flat-namespace
			${CMAKE_C_LINK_FLAGS}
		)
	ENDIF (APPLE)
ELSE (UNIX)
	MESSAGE(STATUS "Windows")
ENDIF (UNIX)

### Setup short variable path names
set(BINDIR ${BIN_INSTALL_DIR})
set(SBINDIR ${SBIN_INSTALL_DIR})
set(SYSCONFDIR ${SYSCONF_INSTALL_DIR})
set(LOCALSTATEDIR ${LOCALSTATE_INSTALL_DIR})
set(MANDIR ${MAN_INSTALL_DIR})
set(DATADIR ${DATA_INSTALL_DIR})
set(LIBDIR ${LIB_INSTALL_DIR})

### Portable settings, shared with configure
INCLUDE (NetrekConfig)

CHECK_LIBRARY_EXISTS (crypt crypt "" HAVE_LIBCRYPT)

### Library checks
FIND_PACKAGE (GDBM)
FIND_PACKAGE (RSA)
FIND_PACKAGE (Curses)
FIND_PACKAGE (X11)
FIND_LIBRARY (MATH_LIBRARIES m)


### Executable check
FIND_PROGRAM (UPTIME_EXECUTABLE
    	NAMES uptime
    	PATHS /usr/bin /usr/local/bin /opt/local/bin
    	DOC "uptime executable"
)
FIND_PROGRAM (XBIFF_EXECUTABLE
    	NAMES xbiff
    	PATHS /usr/bin /usr/local/bin /opt/local/bin
    	DOC "xbiff executable"
)

IF (RSA)
	ADD_DEFINITIONS("-DRSA")
	MESSAGE (STATUS "Building with RSA components active")
ENDIF (RSA)

message(STATUS "Version: ${VERSION}")

### Tests of the parts that every port depends on
ENABLE_TESTING ()
ADD_SUBDIRECTORY (tests/unit)

### The rest is not ported to Windows yet
IF (WIN32 AND NOT NETREK_WIN32_FULL)
	MESSAGE (STATUS "Windows: building the portability tests only, "
		"set NETREK_WIN32_FULL to try the server")
	RETURN ()
ENDIF ()

# do_library do_server rules
ADD_SUBDIRECTORY (ntserv)

# do_listener
ADD_SUBDIRECTORY (newstartd)

# do_robots
ADD_SUBDIRECTORY (robots)

# do_robotsd
ADD_SUBDIRECTORY (robotd)

# do_utilities
ADD_SUBDIRECTORY (tools)
ADD_SUBDIRECTORY (sequencer)

IF (RSA)
	# do_rsa_library
	ADD_SUBDIRECTORY (res-rsa)
ENDIF(RSA)

# do_rsa_utilities
ADD_SUBDIRECTORY (keycomp)

# do_xsg
# it does not link, as it and libnetrek.a define the same variables
OPTION(XSG "build the X11 galaxy viewer" OFF)
IF (XSG)
	ADD_SUBDIRECTORY (xsg)
ENDIF (XSG)

# do_pledit
ADD_SUBDIRECTORY (pledit)


# install docs
ADD_SUBDIRECTORY (docs)
