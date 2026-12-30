# The Qt 6 Widgets shell (ludoris.exe). It only draws what ludoris_application returns and calls backend services from a
# worker thread; no capture, parsing or SQL lives here.
# ShaderTools is used only at build time (qsb compiles the drawing's shaders); nothing of it is linked or shipped.
find_package(Qt6 CONFIG REQUIRED COMPONENTS Core Gui GuiPrivate Widgets Svg ShaderTools)
qt_standard_project_setup()

file(GLOB_RECURSE desktop_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/*.h")
if(NOT LUDORIS_DEV_TOOLS)
  list(FILTER desktop_sources EXCLUDE REGEX "/dev/")
endif()
list(FILTER desktop_sources EXCLUDE REGEX "/pc3d/pc_(scene|camera|mesh)\\.")   # in ludoris_pc_scene

qt_add_executable(ludoris-desktop WIN32 ${desktop_sources})
set_target_properties(ludoris-desktop PROPERTIES OUTPUT_NAME ludoris AUTOMOC ON)
target_link_libraries(ludoris-desktop PRIVATE ludoris_options ludoris_application ludoris_pc_scene Qt6::Core Qt6::Gui
                      Qt6::GuiPrivate Qt6::Widgets Qt6::Svg dwmapi)
qt_add_shaders(ludoris-desktop "pc_shaders" PREFIX "/pc3d" BASE "pc3d/shaders" FILES pc3d/shaders/pc.vert pc3d/shaders/pc.frag)
if(LUDORIS_DEV_TOOLS)
  target_compile_definitions(ludoris-desktop PRIVATE LUDORIS_DEV_TOOLS)
endif()

# The Qt plugins the shell loads at run time, placed beside it: the Windows platform and JPEG artwork support.
function(ludoris_copy_qt_plugin plugin folder)
  add_custom_command(TARGET ludoris-desktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ludoris-desktop>/${folder}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:Qt6::${plugin}>" "$<TARGET_FILE_DIR:ludoris-desktop>/${folder}"
    VERBATIM)
endfunction()
ludoris_copy_qt_plugin(QWindowsIntegrationPlugin platforms)
ludoris_copy_qt_plugin(QJpegPlugin imageformats)
# vcpkg only deploys the DLLs the executables link, so the JPEG plugin's decoder is copied too.
find_file(LUDORIS_JPEG_DLL NAMES jpeg62.dll PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin" NO_DEFAULT_PATH REQUIRED)
add_custom_command(TARGET ludoris-desktop POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LUDORIS_JPEG_DLL}" "$<TARGET_FILE_DIR:ludoris-desktop>"
  VERBATIM)
