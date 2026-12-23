# The portable ZIP (R1): what a player needs and nothing else. `tools\package.ps1` builds it and checks the result.
include(GNUInstallDirs)
find_package(Qt6 CONFIG REQUIRED COMPONENTS Core Gui Widgets Svg)   # imported targets are per directory

set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ".")
set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT ludoris)
set(CMAKE_INSTALL_UCRT_LIBRARIES OFF)   # part of Windows 11
include(InstallRequiredSystemLibraries) # the Visual C++ runtime, beside the programs

set(_vcpkg_bin "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
install(CODE "if(POLICY CMP0207)\n cmake_policy(SET CMP0207 NEW)\nendif()" COMPONENT ludoris)

install(TARGETS ludoris-desktop ludoris-cli RUNTIME_DEPENDENCY_SET ludoris_dlls RUNTIME DESTINATION . COMPONENT ludoris)
install(RUNTIME_DEPENDENCY_SET ludoris_dlls DESTINATION . COMPONENT ludoris
        PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-" "^vcruntime" "^msvcp" "^concrt"
        POST_EXCLUDE_REGEXES "[/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\]"
        DIRECTORIES "${_vcpkg_bin}")

# Qt loads these at run time, so no import table names them.
install(FILES "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>" DESTINATION platforms COMPONENT ludoris)
install(FILES "$<TARGET_FILE:Qt6::QJpegPlugin>" DESTINATION imageformats COMPONENT ludoris)
install(FILES "${_vcpkg_bin}/jpeg62.dll" DESTINATION . COMPONENT ludoris)

# The frame-timing collector, unmodified, with its licence. Ludoris verifies its hash before every use.
file(READ "${CMAKE_SOURCE_DIR}/third_party/presentmon/presentmon.lock.json" _lock)
string(JSON _asset GET "${_lock}" asset)
string(JSON _sha GET "${_lock}" sha256)
set(_presentmon "${CMAKE_SOURCE_DIR}/third_party/presentmon/${_asset}")
if(NOT EXISTS "${_presentmon}")
  message(FATAL_ERROR "PresentMon is missing: run tools\\bootstrap.ps1")
endif()
file(SHA256 "${_presentmon}" _actual)
if(NOT _actual STREQUAL _sha)
  message(FATAL_ERROR "PresentMon does not match presentmon.lock.json: run tools\\bootstrap.ps1")
endif()
install(FILES "${_presentmon}" "${CMAKE_SOURCE_DIR}/third_party/presentmon/presentmon.lock.json"
              "${CMAKE_SOURCE_DIR}/third_party/presentmon/LICENSE.txt" "${CMAKE_SOURCE_DIR}/third_party/presentmon/THIRD_PARTY.txt"
        DESTINATION collectors/PresentMon COMPONENT ludoris)

# REA's two file readers, unmodified, on their own Node.js: exactly the files listed in third_party\rea\files.txt, each
# checked against its hash. Ludoris verifies node.exe again before every use.
set(_rea "${CMAKE_SOURCE_DIR}/external/rea")
file(READ "${CMAKE_SOURCE_DIR}/third_party/rea/rea.lock.json" _rea_lock)
string(JSON _node_sha GET "${_rea_lock}" node exeSha256)
if(NOT EXISTS "${_rea}/node.exe")
  message(FATAL_ERROR "REA is missing: run tools\\bootstrap.ps1")
endif()
file(SHA256 "${_rea}/node.exe" _actual)
if(NOT _actual STREQUAL _node_sha)
  message(FATAL_ERROR "node.exe does not match rea.lock.json: run tools\\bootstrap.ps1")
endif()
install(FILES "${_rea}/node.exe" "${_rea}/NODE_LICENSE.txt" "${CMAKE_SOURCE_DIR}/third_party/rea/rea.lock.json"
        DESTINATION collectors/REA COMPONENT ludoris)
file(STRINGS "${CMAKE_SOURCE_DIR}/third_party/rea/files.txt" _rea_files REGEX "^[0-9a-f]+  ")
foreach(_line IN LISTS _rea_files)
  string(SUBSTRING "${_line}" 0 64 _sha)
  string(SUBSTRING "${_line}" 66 -1 _relative)
  set(_from "${_rea}/package/${_relative}")
  if(NOT EXISTS "${_from}")
    message(FATAL_ERROR "REA file missing: ${_relative}: run tools\\bootstrap.ps1")
  endif()
  file(SHA256 "${_from}" _actual)
  if(NOT _actual STREQUAL _sha)
    message(FATAL_ERROR "REA file changed: ${_relative}: run tools\\bootstrap.ps1")
  endif()
  get_filename_component(_folder "${_relative}" DIRECTORY)
  install(FILES "${_from}" DESTINATION "collectors/REA/package/${_folder}" COMPONENT ludoris)
endforeach()

install(FILES "${CMAKE_SOURCE_DIR}/src/inspection/deep/LudorisExport.java" DESTINATION ghidra COMPONENT ludoris)
install(FILES "${CMAKE_SOURCE_DIR}/docs/package/README.txt" DESTINATION . COMPONENT ludoris)
install(FILES "${CMAKE_SOURCE_DIR}/docs/user-guide.md" "${CMAKE_SOURCE_DIR}/docs/LIMITATIONS.md" "${CMAKE_SOURCE_DIR}/docs/cli.md"
              "${CMAKE_SOURCE_DIR}/docs/live-game-testing.md"
        DESTINATION docs COMPONENT ludoris)

# Third-party notices: the licence text vcpkg recorded for every library that ships or is compiled in.
set(_notices "${CMAKE_BINARY_DIR}/THIRD_PARTY_NOTICES.txt")
file(WRITE "${_notices}" "Ludoris third-party notices\n\n"
"Ludoris uses the libraries below. PresentMon is included as a separate program in collectors\\PresentMon, with its own\n"
"licence files there. The Microsoft Visual C++ runtime files are redistributed under the Visual Studio licence.\n\n"
"REA and Node.js (both MIT licensed)\n"
"  collectors\\REA holds the Node.js program (node.exe, licence and the notices of what it contains in\n"
"  NODE_LICENSE.txt, source at https://nodejs.org/dist/v24.24.0/) and the parts of REA (https://github.com/morluto/rea)\n"
"  that read .NET and IL2CPP files, unmodified, with the JavaScript libraries they use. REA's licence is\n"
"  package\\LICENSE; each library keeps its licence in its own folder under package\\node_modules, and\n"
"  package\\licenses\\npm-runtime-notices.txt holds every library's text, including those whose folder has none.\n"
"  REA's notices also describe optional components that are not part of this copy.\n\n"
"Qt (LGPL version 3)\n"
"  Ludoris links the Qt libraries dynamically. You may replace the Qt6*.dll files and plugins with your own build.\n"
"  Source: Qt 6.12.1 as built by vcpkg commit ${LUDORIS_VCPKG_PIN}\n"
"  https://github.com/microsoft/vcpkg/tree/${LUDORIS_VCPKG_PIN}/ports/qtbase\n"
"  https://download.qt.io/archive/qt/6.12/6.12.1/submodules/\n\n")
foreach(_port IN ITEMS qtbase qtsvg double-conversion pcre2 libpng zlib libjpeg-turbo md4c sqlite3 nlohmann-json cli11
                       vincentlaucsb-csv-parser vincentlaucsb-classify-scalar mio)
  set(_copyright "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${_port}/copyright")
  if(NOT EXISTS "${_copyright}")
    message(FATAL_ERROR "No licence text for ${_port}")
  endif()
  file(READ "${_copyright}" _text)
  file(APPEND "${_notices}" "\n================================================================================\n${_port}\n"
              "================================================================================\n${_text}\n")
endforeach()
install(FILES "${_notices}" DESTINATION docs COMPONENT ludoris)

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME Ludoris)
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "Ludoris-${PROJECT_VERSION}-win64")
set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};${PROJECT_NAME};ludoris;/")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
include(CPack)
