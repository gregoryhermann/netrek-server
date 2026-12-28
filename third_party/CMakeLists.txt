### Code from other projects, for the player database, see README

# without the warnings, and the stand-ins for Unix, of the server
SET_PROPERTY (DIRECTORY PROPERTY COMPILE_OPTIONS "")
IF (NOT MSVC)
	# slow otherwise, as the server is built for debugging
	ADD_COMPILE_OPTIONS (-O2)
ENDIF (NOT MSVC)

ADD_LIBRARY (sqlite3 STATIC sqlite/sqlite3.c)
TARGET_INCLUDE_DIRECTORIES (sqlite3 PUBLIC sqlite)
TARGET_COMPILE_DEFINITIONS (sqlite3 PRIVATE
	SQLITE_THREADSAFE=0
	SQLITE_OMIT_LOAD_EXTENSION
	SQLITE_DEFAULT_FILE_PERMISSIONS=0600
)

ADD_LIBRARY (argon2 STATIC
	argon2/src/argon2.c
	argon2/src/core.c
	argon2/src/encoding.c
	argon2/src/ref.c
	argon2/src/blake2/blake2b.c
)
TARGET_INCLUDE_DIRECTORIES (argon2 PUBLIC argon2/include)
TARGET_COMPILE_DEFINITIONS (argon2 PRIVATE ARGON2_NO_THREADS)
