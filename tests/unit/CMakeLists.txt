file(GLOB unit_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
ludoris_add_test(ludoris_unit_tests LABELS unit SOURCES ${unit_sources} LINK ludoris_domain ludoris_platform)
