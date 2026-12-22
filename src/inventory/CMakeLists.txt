ludoris_add_library(ludoris_inventory LINK ludoris_platform)
target_link_libraries(ludoris_inventory PUBLIC
  dxgi gdi32 user32 cfgmgr32 pdh psapi wintrust crypt32 bcrypt advapi32 ole32)
