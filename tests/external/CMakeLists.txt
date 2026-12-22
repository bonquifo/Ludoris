# Label `external`: every *_test.cpp under this directory (the directory is skipped until a test exists).
file(GLOB_RECURSE external_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp")
if(external_tests)
  ludoris_add_test(ludoris_external_tests LABELS external SOURCES ${external_tests} LINK ludoris_analysis ludoris_storage ludoris_platform ludoris_domain)
endif()
