# Unit and replay tests (label `capture`): every *_test.cpp under this directory except *_real_test.cpp.
# Real-capture tests (label `capture_real`, need ETW rights and the self-owned renderer): every *_real_test.cpp.
file(GLOB_RECURSE capture_all CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
set(capture_unit ${capture_all})
set(capture_real ${capture_all})
list(FILTER capture_unit EXCLUDE REGEX "_real_test\\.cpp$")
list(FILTER capture_real INCLUDE REGEX "_real_test\\.cpp$")
ludoris_add_test(ludoris_capture_tests LABELS capture SOURCES ${capture_unit} LINK ludoris_capture ludoris_inventory ludoris_storage ludoris_platform ludoris_domain)
if(capture_real)
  ludoris_add_test(ludoris_capture_real_tests LABELS capture_real SOURCES ${capture_real} LINK ludoris_capture ludoris_analysis ludoris_inventory ludoris_storage ludoris_platform ludoris_domain)
  # The real tests launch the self-owned renderer from the build's bin directory, so it must be built with them.
  add_dependencies(ludoris_capture_real_tests ludoris-test-renderer)
endif()
