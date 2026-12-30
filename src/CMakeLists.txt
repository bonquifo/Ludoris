# Backend libraries (never link Qt). Targets are appended to LUDORIS_BACKEND_TARGETS for the UI-free check.
set(LUDORIS_BACKEND_TARGETS "" CACHE INTERNAL "")

function(ludoris_add_library name)
  cmake_parse_arguments(L "" "" "LINK" ${ARGN})
  file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
  add_library(${name} STATIC ${sources})
  target_include_directories(${name} PUBLIC "${CMAKE_SOURCE_DIR}/src")
  target_link_libraries(${name} PUBLIC ludoris_options ${L_LINK})
  set(LUDORIS_BACKEND_TARGETS ${LUDORIS_BACKEND_TARGETS} ${name} CACHE INTERNAL "")
endfunction()

add_subdirectory(domain)
add_subdirectory(platform)
# Phase libraries are picked up automatically once their directory has a CMakeLists.txt (order matters: dependencies first).
foreach(_dir IN ITEMS storage inventory inspection capture analysis application)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_dir}/CMakeLists.txt" AND NOT _dir IN_LIST LUDORIS_SKIP_DIRS)
    add_subdirectory(${_dir})
  endif()
endforeach()
add_subdirectory(cli)
# The layout behind the 3D drawing of the PC (desktop/pc3d) needs no Qt, so it is its own library and tested everywhere.
add_library(ludoris_pc_scene STATIC desktop/pc3d/pc_scene.cpp desktop/pc3d/pc_camera.cpp desktop/pc3d/pc_mesh.cpp)
target_include_directories(ludoris_pc_scene PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(ludoris_pc_scene PUBLIC ludoris_options ludoris_application)
if(LUDORIS_BUILD_DESKTOP)
  add_subdirectory(desktop)
endif()
