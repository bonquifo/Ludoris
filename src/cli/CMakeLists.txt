file(GLOB_RECURSE cli_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
add_executable(ludoris-cli ${cli_sources})
target_link_libraries(ludoris-cli PRIVATE ludoris_options ludoris_domain ludoris_platform CLI11::CLI11)
set(LUDORIS_BACKEND_TARGETS ${LUDORIS_BACKEND_TARGETS} ludoris-cli CACHE INTERNAL "")
