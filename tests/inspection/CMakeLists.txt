enable_language(RC)
file(GLOB inspection_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp")
ludoris_add_test(ludoris_inspection_tests LABELS inspection SOURCES ${inspection_sources} LINK ludoris_application ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)

# Self-owned programs that only carry a version resource (never run by the tests).
foreach(_name IN ITEMS titled generic)
  add_executable(version_fx_${_name} version_fixture.cpp version_fixture.rc)
  set_target_properties(version_fx_${_name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fixtures")
  add_dependencies(ludoris_inspection_tests version_fx_${_name})
endforeach()
target_compile_definitions(version_fx_titled PRIVATE "FIXTURE_PRODUCT=\"Fixture Quest\"")
target_compile_definitions(version_fx_generic PRIVATE "FIXTURE_PRODUCT=\"Unreal Engine\"")
target_compile_definitions(ludoris_inspection_tests PRIVATE
  LUDORIS_FX_TITLED="$<TARGET_FILE:version_fx_titled>" LUDORIS_FX_GENERIC="$<TARGET_FILE:version_fx_generic>")
