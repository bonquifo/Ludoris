# The game code reader on hand-written inputs (label `gamecode`), and on the self-built Unity fixtures with the shipped
# copy of REA (label `gamecode_real`, skips when they are absent).
ludoris_add_test(ludoris_gamecode_tests LABELS gamecode SOURCES gamecode_test.cpp
  LINK ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)
ludoris_add_test(ludoris_gamecode_real_tests LABELS gamecode_real SOURCES gamecode_real_test.cpp LINK ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)
target_compile_definitions(ludoris_gamecode_real_tests PRIVATE LUDORIS_REPO_ROOT="${CMAKE_SOURCE_DIR}")
