# x64, dynamic CRT and libraries (Qt must be dynamic for LGPL compliance), forced to the MSVC 14.50 (VS 2026) toolset.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_PLATFORM_TOOLSET v145)
