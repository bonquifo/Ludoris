# Runs the real Ghidra adapter against the self-owned pe_fx_gfx fixture. Skips (and says so) when Ghidra or a JDK is absent.
ludoris_add_test(ludoris_deep_real_tests LABELS deep_real SOURCES deep_real_test.cpp LINK ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)
add_dependencies(ludoris_deep_real_tests pe_fx_gfx)
target_compile_definitions(ludoris_deep_real_tests PRIVATE LUDORIS_FX_GFX="$<TARGET_FILE:pe_fx_gfx>")
