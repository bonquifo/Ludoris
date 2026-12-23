# Label `prediction`: comparison, prediction, reference interchange and export tests (synthetic runs; nothing measured).
file(GLOB_RECURSE prediction_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp")
ludoris_add_test(ludoris_prediction_tests LABELS prediction SOURCES ${prediction_tests} LINK ludoris_analysis ludoris_storage ludoris_platform ludoris_domain)
