# Label `diagnostics`: every *_test.cpp under this directory.
file(GLOB_RECURSE diagnostics_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp")
ludoris_add_test(ludoris_diagnostics_tests LABELS diagnostics SOURCES ${diagnostics_tests} LINK ludoris_analysis ludoris_storage ludoris_platform ludoris_domain)
