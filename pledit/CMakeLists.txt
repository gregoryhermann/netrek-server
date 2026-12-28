### First setup the includes and link paths
INCLUDE_DIRECTORIES (
	${CMAKE_BINARY_DIR}
	${CMAKE_SOURCE_DIR}/include
	${CMAKE_CURRENT_SOURCE_DIR}	
)

### Defines
#ADD_DEFINITIONS ("-DFEATURE_PACKETS")

SET (pledit_SOURCES
	main.c 
	edit.c 
	input.c
)

### pledit linker
ADD_EXECUTABLE (pledit ${pledit_SOURCES})
TARGET_LINK_LIBRARIES (pledit 
	netrek 
	${CURSES_LIBRARY}
)

### Install targets
INSTALL (
	TARGETS pledit
	RUNTIME DESTINATION lib
)
