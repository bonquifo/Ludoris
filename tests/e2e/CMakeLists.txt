# Label `cli_e2e`: the whole backend through ludoris-cli, with the self-owned test renderer as the game. Needs real
# capture rights, an NVIDIA GPU and a visible desktop, so it is registered for the Release preset only.
get_filename_component(_preset "${CMAKE_BINARY_DIR}" NAME)
if(_preset STREQUAL "x64-release")
  add_test(NAME cli_e2e
           COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_SOURCE_DIR}/tools/e2e.ps1" -Preset ${_preset})
  set_tests_properties(cli_e2e PROPERTIES LABELS "cli_e2e" TIMEOUT 900 RUN_SERIAL TRUE)
endif()
