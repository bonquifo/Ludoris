file(GLOB storage_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
ludoris_add_test(ludoris_storage_tests LABELS storage SOURCES ${storage_sources} LINK ludoris_storage ludoris_platform ludoris_domain)
