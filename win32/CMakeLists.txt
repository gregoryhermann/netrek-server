### Windows only: what the server expects of Unix, see include/win32/compat.h
ADD_LIBRARY (win32compat STATIC
	files.c
	ipc.c
	process.c
	signals.c
	sockets.c
	spawn.c
)

# these files use the Windows functions, not the replacements
TARGET_COMPILE_DEFINITIONS (win32compat PRIVATE WIN32_COMPAT_SOURCE)
TARGET_LINK_LIBRARIES (win32compat ws2_32 bcrypt)
