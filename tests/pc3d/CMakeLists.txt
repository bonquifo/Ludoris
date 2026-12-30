# Label `pc3d`: the layout, camera, picking and triangles of the PC drawing (no Qt, no GPU; synthetic parts).
file(GLOB_RECURSE pc3d_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp")
ludoris_add_test(ludoris_pc3d_tests LABELS pc3d SOURCES ${pc3d_tests} LINK ludoris_pc_scene ludoris_application ludoris_domain)
