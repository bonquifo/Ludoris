# Locates fxc.exe from the Windows SDK and defines ludoris_renderer_compile_shader().
get_filename_component(_rc_dir "${CMAKE_RC_COMPILER}" DIRECTORY)
set(_fxc_hints "${_rc_dir}")
foreach(_v WindowsSdkVerBinPath WindowsSdkBinPath)
  if(DEFINED ENV{${_v}})
    list(APPEND _fxc_hints "$ENV{${_v}}/x64" "$ENV{${_v}}")
  endif()
endforeach()
find_program(LUDORIS_FXC fxc.exe HINTS ${_fxc_hints})
if(NOT LUDORIS_FXC)
  message(FATAL_ERROR
    "fxc.exe (HLSL compiler) was not found. It ships with the Windows 10/11 SDK (bin\\<version>\\x64\\fxc.exe). "
    "Install the Windows SDK, or set LUDORIS_FXC to its full path, or configure with -DLUDORIS_SKIP_DIRS=renderer.")
endif()
message(STATUS "Renderer HLSL compiler: ${LUDORIS_FXC}")

# ludoris_renderer_compile_shader(<out_var> <entry> <profile> <source>) -> generated header with `const BYTE g_<entry>[]`
function(ludoris_renderer_compile_shader out_var entry profile source)
  set(_out "${CMAKE_BINARY_DIR}/generated/renderer/${entry}.h")
  add_custom_command(
    OUTPUT "${_out}"
    COMMAND "${LUDORIS_FXC}" /nologo /T ${profile} /E ${entry} /O3 /WX /Vn g_${entry} /Fh "${_out}" "${source}"
    DEPENDS "${source}"
    COMMENT "fxc ${entry} (${profile})"
    VERBATIM)
  set(${out_var} "${_out}" PARENT_SCOPE)
endfunction()
