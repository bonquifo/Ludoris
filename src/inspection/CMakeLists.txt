# Embeds text resources (rule table, Ghidra scripts) as C++ strings so they ship inside the binary and rebuild when edited.
function(ludoris_embed_text input symbol out_var)
  set(_cpp "${CMAKE_BINARY_DIR}/generated/${symbol}.cpp")
  add_custom_command(
    OUTPUT "${_cpp}"
    COMMAND ${CMAKE_COMMAND} -DINPUT=${input} -DOUTPUT=${_cpp} -DSYMBOL=${symbol} -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_json.cmake"
    DEPENDS "${input}" "${CMAKE_CURRENT_SOURCE_DIR}/embed_json.cmake"
    COMMENT "Embedding ${symbol}")
  set(${out_var} "${_cpp}" PARENT_SCOPE)
endfunction()

ludoris_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/rules/inspection_rules.json" kEmbeddedRulesJson _rules_cpp)
ludoris_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/deep/LudorisExport.java" kLudorisExportScript _export_cpp)
ludoris_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/deep/LudorisPre.java" kLudorisPreScript _pre_cpp)
ludoris_embed_text("${CMAKE_SOURCE_DIR}/third_party/rea/rea.lock.json" kReaLockJson _rea_cpp)
ludoris_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/rules/code_rules.json" kEmbeddedCodeRulesJson _code_rules_cpp)

ludoris_add_library(ludoris_inspection LINK ludoris_domain ludoris_platform ludoris_storage)
target_sources(ludoris_inspection PRIVATE "${_rules_cpp}" "${_export_cpp}" "${_pre_cpp}" "${_rea_cpp}"
                                           "${_code_rules_cpp}")
target_link_libraries(ludoris_inspection PUBLIC version wintrust crypt32)
