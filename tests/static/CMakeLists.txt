file(GLOB static_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
ludoris_add_test(ludoris_static_tests LABELS static SOURCES ${static_sources} LINK ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)

# Self-owned fixtures whose import tables the tests read (never run).
add_executable(pe_fx_gfx fixtures/gfx.cpp)
target_link_libraries(pe_fx_gfx PRIVATE d3d12 dxgi)
set_target_properties(pe_fx_gfx PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fixtures")
add_executable(pe_fx_delay fixtures/delay.cpp)
target_link_libraries(pe_fx_delay PRIVATE d3d11 dxgi delayimp)
target_link_options(pe_fx_delay PRIVATE /DELAYLOAD:d3d11.dll /DELAYLOAD:dxgi.dll)
set_target_properties(pe_fx_delay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fixtures")
add_dependencies(ludoris_static_tests pe_fx_gfx pe_fx_delay)
target_compile_definitions(ludoris_static_tests PRIVATE
  LUDORIS_FX_GFX="$<TARGET_FILE:pe_fx_gfx>" LUDORIS_FX_DELAY="$<TARGET_FILE:pe_fx_delay>")
