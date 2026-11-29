add_executable(nfs_game_overlay WIN32
    capture.cpp
    main.cpp
    overlay.cpp
    renderer.cpp
    target.cpp
    verification.cpp)
nfs_windows_target(nfs_game_overlay)
target_compile_definitions(nfs_game_overlay PRIVATE NFS_GUI_VERSION="${PROJECT_VERSION}")
target_link_libraries(nfs_game_overlay PRIVATE nfs_ui nfs_settings_win32 nfs_log_win32
    nfs_platform_win32 nfs_renderer_dx11 nfs_imgui_win32 nfs_imgui_dx11
    d3d11 dcomp dwmapi runtimeobject windowsapp shell32)
set_target_properties(nfs_game_overlay PROPERTIES
    OUTPUT_NAME NFS2015Overlay
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/runtime/$<CONFIG>")
add_dependencies(nfs_game_overlay gui_fonts)
install(TARGETS nfs_game_overlay RUNTIME DESTINATION .)

nfs_expect_links(nfs_game_overlay PRIVATE nfs_ui nfs_settings_win32 nfs_log_win32
    nfs_platform_win32 nfs_renderer_dx11 nfs_imgui_win32 nfs_imgui_dx11
    d3d11 dcomp dwmapi runtimeobject windowsapp shell32)
nfs_check_targets("${PROJECT_SOURCE_DIR}/src")
