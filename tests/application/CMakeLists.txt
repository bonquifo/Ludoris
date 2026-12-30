# Label `application`: the screen view models behind the desktop shell (no Qt needed; rows are seeded, nothing measured).
file(GLOB_RECURSE application_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp")
ludoris_add_test(ludoris_application_tests LABELS application SOURCES ${application_tests}
                 LINK ludoris_application ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)
