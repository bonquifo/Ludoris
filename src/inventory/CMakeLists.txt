ludoris_add_library(ludoris_inventory LINK ludoris_platform)
target_link_libraries(ludoris_inventory PUBLIC
  dxgi gdi32 user32 cfgmgr32 pdh psapi wintrust crypt32 bcrypt advapi32 ole32)

# The processor table ships beside the programs; developer and test builds get the same layout.
configure_file("${CMAKE_SOURCE_DIR}/data/processors.csv" "${CMAKE_BINARY_DIR}/bin/data/processors.csv" COPYONLY)
