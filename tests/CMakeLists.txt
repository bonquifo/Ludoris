include(GoogleTest)

# ludoris_add_test(<name> LABELS <labels...> SOURCES <files...> LINK <libs...>)
function(ludoris_add_test name)
  cmake_parse_arguments(T "" "" "LABELS;SOURCES;LINK" ${ARGN})
  add_executable(${name} ${T_SOURCES} "${CMAKE_SOURCE_DIR}/tests/support/test_main.cpp")
  target_include_directories(${name} PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/tests")
  target_link_libraries(${name} PRIVATE ludoris_options ${T_LINK} GTest::gtest GTest::gmock)
  gtest_discover_tests(${name} DISCOVERY_MODE PRE_TEST PROPERTIES LABELS "${T_LABELS}")
endfunction()

add_subdirectory(unit)
