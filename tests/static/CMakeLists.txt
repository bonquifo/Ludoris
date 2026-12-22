file(GLOB static_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
ludoris_add_test(ludoris_static_tests LABELS static SOURCES ${static_sources} LINK ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)
