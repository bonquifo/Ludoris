# Hardware inventory tests.
#   inventory       - no hardware or rights needed (fixtures and injected providers only)
#   inventory_real  - runs against this host (real NVML, DXGI, SMBIOS, storage, PDH; no elevation needed)
ludoris_add_test(ludoris_inventory_tests LABELS inventory
  SOURCES smbios_parser_test.cpp adapter_mapping_test.cpp nvml_status_test.cpp capability_test.cpp
          snapshot_assembly_test.cpp storage_logic_test.cpp file_trust_test.cpp
          form_factor_test.cpp processor_table_test.cpp
  LINK ludoris_inventory ludoris_platform ludoris_domain)
target_compile_definitions(ludoris_inventory_tests PRIVATE LUDORIS_REPO_ROOT="${CMAKE_SOURCE_DIR}")

ludoris_add_test(ludoris_inventory_real_tests LABELS inventory_real
  SOURCES inventory_real_test.cpp
  LINK ludoris_inventory ludoris_platform ludoris_domain)
