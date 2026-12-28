include_directories(${PROJECT_BINARY_DIR} ${PROJECT_SOURCE_DIR}/include)

add_executable(test_atomics atomics.c)
add_test(NAME atomics COMMAND test_atomics)

add_executable(test_layout layout.c)
add_test(NAME layout COMMAND test_layout)
if(WIN32)
  # stands in for the Unix headers that the server includes
  target_include_directories(test_layout PRIVATE ${PROJECT_SOURCE_DIR}/include/win32)
endif()
