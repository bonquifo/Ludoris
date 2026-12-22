# Embed rules/inspection_rules.json as a C++ string so the rule table ships inside the binary (and rebuilds when edited).
set(_rules_json "${CMAKE_CURRENT_SOURCE_DIR}/rules/inspection_rules.json")
set(_rules_cpp "${CMAKE_BINARY_DIR}/generated/inspection_rules_data.cpp")
add_custom_command(
  OUTPUT "${_rules_cpp}"
  COMMAND ${CMAKE_COMMAND} -DINPUT=${_rules_json} -DOUTPUT=${_rules_cpp} -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_json.cmake"
  DEPENDS "${_rules_json}" "${CMAKE_CURRENT_SOURCE_DIR}/embed_json.cmake"
  COMMENT "Embedding inspection rules")

ludoris_add_library(ludoris_inspection LINK ludoris_domain ludoris_platform ludoris_storage)
target_sources(ludoris_inspection PRIVATE "${_rules_cpp}")
target_link_libraries(ludoris_inspection PUBLIC version wintrust crypt32)
