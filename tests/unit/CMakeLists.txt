include_directories(${PROJECT_BINARY_DIR} ${PROJECT_SOURCE_DIR}/include)

add_executable(test_atomics atomics.c)
add_test(NAME atomics COMMAND test_atomics)

add_executable(test_layout layout.c)
add_test(NAME layout COMMAND test_layout)

if(WIN32)
  add_executable(test_win32 win32.c)
  add_test(NAME win32 COMMAND test_win32)
endif()
