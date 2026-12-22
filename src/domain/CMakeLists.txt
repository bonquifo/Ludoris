configure_file(build_info.h.in "${CMAKE_BINARY_DIR}/generated/ludoris/build_info.h" @ONLY)
ludoris_add_library(ludoris_domain LINK nlohmann_json::nlohmann_json)
target_include_directories(ludoris_domain PUBLIC "${CMAKE_BINARY_DIR}/generated")
