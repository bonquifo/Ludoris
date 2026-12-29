ludoris_add_test(ludoris_settings_tests LABELS settings SOURCES settings_test.cpp
                 LINK ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)
# Reads the installed NVIDIA driver's profile for the test renderer's path (read-only); needs an NVIDIA GPU.
ludoris_add_test(ludoris_settings_real_tests LABELS settings_real SOURCES nvidia_real_test.cpp
                 LINK ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)
if(TARGET ludoris-test-renderer)
  add_dependencies(ludoris_settings_real_tests ludoris-test-renderer)
  target_compile_definitions(ludoris_settings_real_tests PRIVATE
    LUDORIS_TEST_RENDERER="$<TARGET_FILE:ludoris-test-renderer>")
endif()
