# Self-owned test renderer (test infrastructure; never part of production src\ or the shipped package).
#   ludoris_renderer_core        argument/scenario parsing, frame limiter math, ground-truth CSV (no D3D, no window)
#   ludoris-test-renderer        the D3D11 program (HLSL compiled at build time with fxc)
#   ludoris_renderer_tests       label `renderer`       unit tests of the core
#   ludoris_renderer_real_tests  label `renderer_real`  launches the built renderer (needs a desktop session and a GPU)
include("${CMAKE_CURRENT_SOURCE_DIR}/shaders/compile_shaders.cmake")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated/renderer")

file(GLOB core_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/core/*.cpp")
add_library(ludoris_renderer_core STATIC ${core_sources})
target_include_directories(ludoris_renderer_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/core")
target_link_libraries(ludoris_renderer_core PUBLIC ludoris_options ludoris_domain ludoris_platform)

set(_scene_hlsl "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene.hlsl")
ludoris_renderer_compile_shader(_vs_scene VSScene vs_5_0 "${_scene_hlsl}")
ludoris_renderer_compile_shader(_ps_scene PSScene ps_5_0 "${_scene_hlsl}")
ludoris_renderer_compile_shader(_vs_full  VSFull  vs_5_0 "${_scene_hlsl}")
ludoris_renderer_compile_shader(_ps_load  PSLoad  ps_5_0 "${_scene_hlsl}")
ludoris_renderer_compile_shader(_ps_blit  PSBlit  ps_5_0 "${_scene_hlsl}")

file(GLOB app_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/app/*.cpp")
add_executable(ludoris-test-renderer ${app_sources} ${_vs_scene} ${_ps_scene} ${_vs_full} ${_ps_load} ${_ps_blit})
target_include_directories(ludoris-test-renderer PRIVATE "${CMAKE_BINARY_DIR}/generated/renderer" "${CMAKE_CURRENT_SOURCE_DIR}/app")
target_link_libraries(ludoris-test-renderer PRIVATE ludoris_renderer_core d3d11 dxgi dxguid d3dcompiler user32)

# Loaded by --load-dll from the renderer's own folder.
add_library(ludoris-test-plugin SHARED "${CMAKE_CURRENT_SOURCE_DIR}/plugin/plugin.cpp")
target_link_libraries(ludoris-test-plugin PRIVATE ludoris_options)
add_dependencies(ludoris-test-renderer ludoris-test-plugin)

file(GLOB_RECURSE renderer_test_all CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
set(renderer_unit ${renderer_test_all})
set(renderer_real ${renderer_test_all})
list(FILTER renderer_unit EXCLUDE REGEX "_real_test\\.cpp$")
list(FILTER renderer_real INCLUDE REGEX "_real_test\\.cpp$")
ludoris_add_test(ludoris_renderer_tests LABELS renderer SOURCES ${renderer_unit} LINK ludoris_renderer_core)
target_include_directories(ludoris_renderer_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
if(renderer_real)
  ludoris_add_test(ludoris_renderer_real_tests LABELS renderer_real SOURCES ${renderer_real} LINK ludoris_renderer_core user32)
  target_include_directories(ludoris_renderer_real_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
  add_dependencies(ludoris_renderer_real_tests ludoris-test-renderer)
endif()
