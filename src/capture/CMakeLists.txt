# Capture (C1, C2): clock, process watcher, owned child processes, PresentMon adapter, sensors, spool, CaptureService.
# All sources under this directory are picked up automatically (ludoris_add_library globs recursively).
set(_roles_cpp "${CMAKE_BINARY_DIR}/generated/kModuleRolesJson.cpp")
add_custom_command(
  OUTPUT "${_roles_cpp}"
  COMMAND ${CMAKE_COMMAND} -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/etw/module_roles.json -DOUTPUT=${_roles_cpp}
          -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_module_roles.cmake"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/etw/module_roles.json" "${CMAKE_CURRENT_SOURCE_DIR}/embed_module_roles.cmake"
  COMMENT "Embedding module roles")

# ludoris_inspection: the detailed trace reads the function table of the game's program file (read-only).
ludoris_add_library(ludoris_capture LINK ludoris_domain ludoris_platform ludoris_storage ludoris_inventory ludoris_inspection)
target_sources(ludoris_capture PRIVATE "${_roles_cpp}")
target_link_libraries(ludoris_capture PUBLIC pdh psapi advapi32 tdh powrprof dwmapi)
