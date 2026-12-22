# Label `metrics`: every *_test.cpp under this directory (the directory is skipped until a test exists).
file(GLOB_RECURSE metrics_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp")
if(metrics_tests)
  ludoris_add_test(ludoris_metrics_tests LABELS metrics SOURCES ${metrics_tests} LINK ludoris_analysis ludoris_storage ludoris_platform ludoris_domain)
endif()
