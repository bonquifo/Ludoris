# Usage: cmake -DINPUT=<file> -DOUTPUT=<cpp> -P embed_module_roles.cmake
# Embeds module_roles.json as `const char* const ludoris::capture::etw::kModuleRolesJson`.
file(READ "${INPUT}" content)
file(WRITE "${OUTPUT}" "// Generated from module_roles.json. Do not edit.\nnamespace ludoris::capture::etw {\nextern const char* const kModuleRolesJson;\nconst char* const kModuleRolesJson = R\"LUDORIS_EMBED(${content})LUDORIS_EMBED\";\n}  // namespace ludoris::capture::etw\n")
