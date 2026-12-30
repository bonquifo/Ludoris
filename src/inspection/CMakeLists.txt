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
ludoris_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/rules/signature_rules.json" kEmbeddedSignatureRulesJson _signature_rules_cpp)
ludoris_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/launchers/launcher_rules.json" kEmbeddedLauncherRulesJson _launcher_rules_cpp)
ludoris_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/protection/anti_cheat_rules.json" kEmbeddedAntiCheatRulesJson _anti_cheat_rules_cpp)
ludoris_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/engine/engine_log_rules.json" kEmbeddedEngineLogRulesJson _engine_log_rules_cpp)

ludoris_add_library(ludoris_inspection LINK ludoris_domain ludoris_platform ludoris_storage)
target_sources(ludoris_inspection PRIVATE "${_rules_cpp}" "${_export_cpp}" "${_pre_cpp}" "${_rea_cpp}"
                                           "${_code_rules_cpp}" "${_signature_rules_cpp}" "${_launcher_rules_cpp}"
                                           "${_anti_cheat_rules_cpp}" "${_engine_log_rules_cpp}")
target_link_libraries(ludoris_inspection PUBLIC version wintrust crypt32)

# WP4 settings snapshots: the known-location table, and the NVAPI headers (MIT) for the read-only driver profile.
ludoris_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/settings/settings_locations.json" kSettingsLocationsJson _locations_cpp)
target_sources(ludoris_inspection PRIVATE "${_locations_cpp}")
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/external/nvapi/nvapi.h")
  message(FATAL_ERROR "NVAPI headers are missing: run tools\\bootstrap.ps1")
endif()
target_include_directories(ludoris_inspection SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/external/nvapi")
target_link_libraries(ludoris_inspection PUBLIC advapi32 ole32 shell32 powrprof)
