include_directories(${PROJECT_BINARY_DIR} ${PROJECT_SOURCE_DIR}/include)

add_executable(test_atomics atomics.c)
add_test(NAME atomics COMMAND test_atomics)

add_executable(test_layout layout.c)
add_test(NAME layout COMMAND test_layout)

# the player database, with the code of the server
if(NOT WIN32 OR NETREK_WIN32_FULL)
  add_executable(test_db db.c)
  target_link_libraries(test_db netrek)
  add_test(NAME db COMMAND test_db)
endif()

if(WIN32)
  add_executable(test_win32 win32.c)
  add_test(NAME win32 COMMAND test_win32)

  # needs a running server, so it is not one of the tests that ctest runs
  if(NETREK_WIN32_FULL)
    add_executable(player player.c)
  endif()
endif()
