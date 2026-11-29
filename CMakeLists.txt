cmake_minimum_required(VERSION 3.24)
project(NFS2015Gui VERSION 0.1.1 LANGUAGES C CXX)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Use a Windows x64 MSVC toolchain.")
endif()

include(CTest)
option(NFS_GUI_ANALYZE "Run the MSVC analyzer on project sources" OFF)

set(imgui_dir external/imgui)
add_library(dear_imgui STATIC
    ${imgui_dir}/imgui.cpp
    ${imgui_dir}/imgui_draw.cpp
    ${imgui_dir}/imgui_tables.cpp
    ${imgui_dir}/imgui_widgets.cpp
    ${imgui_dir}/backends/imgui_impl_win32.cpp
    ${imgui_dir}/backends/imgui_impl_dx11.cpp)
target_include_directories(dear_imgui SYSTEM PUBLIC ${imgui_dir} ${imgui_dir}/backends)
target_compile_features(dear_imgui PUBLIC cxx_std_20)
target_compile_definitions(dear_imgui PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(dear_imgui PUBLIC d3d11 d3dcompiler dxgi dwmapi)

function(stage01_target target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
    if(NFS_GUI_ANALYZE)
        target_compile_options(${target} PRIVATE /analyze)
    endif()
    target_compile_definitions(${target} PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE
        NFS_GUI_VERSION="${PROJECT_VERSION}")
endfunction()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    shaders/fullscreen.hlsl shaders/blur.hlsl shaders/scene.hlsl)
file(READ shaders/fullscreen.hlsl fullscreen_hlsl)
file(READ shaders/blur.hlsl blur_hlsl)
file(READ shaders/scene.hlsl scene_hlsl)
configure_file(shaders/shaders.hpp.in generated/shaders.hpp @ONLY)

add_library(nfs_gui STATIC
    src/core/color.cpp
    src/core/log.cpp
    src/core/settings.cpp
    src/gui/animation.cpp
    src/gui/gui.cpp
    src/gui/theme.cpp
    src/gui/widgets.cpp
    src/platform/win32/input.cpp
    src/renderer/dx11/blur.cpp
    src/renderer/dx11/frame_gui.cpp
    src/renderer/dx11/pass.cpp)
stage01_target(nfs_gui)
target_include_directories(nfs_gui PUBLIC src PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(nfs_gui PUBLIC dear_imgui PRIVATE shell32 ole32)

add_executable(nfs_gui_host WIN32
    tools/gui_host/benchmarks.cpp
    tools/gui_host/main.cpp
    tools/gui_host/renderer.cpp
    tools/gui_host/verification.cpp)
stage01_target(nfs_gui_host)
target_include_directories(nfs_gui_host PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(nfs_gui_host PRIVATE nfs_gui windowscodecs ole32 shell32 psapi)
set_target_properties(nfs_gui_host PROPERTIES OUTPUT_NAME NFS2015GuiHost)

add_executable(nfs_game_overlay WIN32
    tools/game_overlay/capture.cpp
    tools/game_overlay/main.cpp
    tools/game_overlay/overlay.cpp
    tools/game_overlay/renderer.cpp
    tools/game_overlay/target.cpp
    tools/game_overlay/verification.cpp)
stage01_target(nfs_game_overlay)
target_link_libraries(nfs_game_overlay PRIVATE nfs_gui dcomp dwmapi runtimeobject windowsapp shell32)
set_target_properties(nfs_game_overlay PROPERTIES OUTPUT_NAME NFS2015Overlay)

set(minhook_dir external/minhook)
add_library(nfs_min_hook STATIC
    ${minhook_dir}/src/buffer.c
    ${minhook_dir}/src/hook.c
    ${minhook_dir}/src/trampoline.c
    ${minhook_dir}/src/hde/hde64.c)
target_include_directories(nfs_min_hook SYSTEM PUBLIC ${minhook_dir}/include)

add_library(nfs_game_asi MODULE
    src/game/entry.cpp
    src/game/frame_session.cpp
    src/game/window_input.cpp)
stage01_target(nfs_game_asi)
target_link_libraries(nfs_game_asi PRIVATE nfs_gui nfs_min_hook comctl32)
set_target_properties(nfs_game_asi PROPERTIES
    OUTPUT_NAME NFS2015Gui SUFFIX ".asi"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/runtime/$<CONFIG>/plugins")

set(gui_fonts assets/fonts/Barlow-Medium.ttf assets/fonts/Barlow-SemiBold.ttf)
foreach(font IN LISTS gui_fonts)
    get_filename_component(font_name "${font}" NAME)
    set(font_copy "${CMAKE_CURRENT_BINARY_DIR}/runtime/$<CONFIG>/assets/fonts/${font_name}")
    add_custom_command(OUTPUT "${font_copy}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/runtime/$<CONFIG>/assets/fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/${font}" "${font_copy}"
        DEPENDS "${font}" VERBATIM)
    list(APPEND runtime_fonts "${font_copy}")
endforeach()
add_custom_target(gui_fonts DEPENDS ${runtime_fonts})
add_dependencies(nfs_gui_host gui_fonts)
add_dependencies(nfs_game_overlay gui_fonts)
set_target_properties(nfs_gui_host nfs_game_overlay PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/runtime/$<CONFIG>")

install(TARGETS nfs_gui_host nfs_game_overlay RUNTIME DESTINATION .)
install(FILES ${gui_fonts} DESTINATION assets/fonts)
install(FILES THIRD_PARTY_NOTICES.md DESTINATION .)
install(FILES ${imgui_dir}/LICENSE.txt DESTINATION licenses RENAME dear-imgui.txt)
install(FILES assets/licenses/Barlow-OFL.txt DESTINATION licenses)

install(TARGETS nfs_game_asi LIBRARY DESTINATION plugins COMPONENT internal_gui EXCLUDE_FROM_ALL)
install(FILES src/game/dinput8.ini DESTINATION . COMPONENT internal_gui EXCLUDE_FROM_ALL)
install(FILES THIRD_PARTY_NOTICES.md DESTINATION . COMPONENT internal_gui EXCLUDE_FROM_ALL)
install(FILES ${gui_fonts} DESTINATION plugins/NFS2015Gui/fonts COMPONENT internal_gui EXCLUDE_FROM_ALL)
install(FILES ${imgui_dir}/LICENSE.txt DESTINATION licenses RENAME dear-imgui.txt
    COMPONENT internal_gui EXCLUDE_FROM_ALL)
install(FILES ${minhook_dir}/LICENSE.txt DESTINATION licenses RENAME minhook.txt
    COMPONENT internal_gui EXCLUDE_FROM_ALL)
install(FILES assets/licenses/Barlow-OFL.txt DESTINATION licenses COMPONENT internal_gui EXCLUDE_FROM_ALL)

if(BUILD_TESTING)
    add_executable(nfs_gui_core_tests tests/core_tests.cpp)
    stage01_target(nfs_gui_core_tests)
    target_link_libraries(nfs_gui_core_tests PRIVATE nfs_gui)
    add_test(NAME gui.core COMMAND nfs_gui_core_tests)
    add_executable(nfs_game_input_tests tests/game_input_tests.cpp src/game/window_input.cpp)
    stage01_target(nfs_game_input_tests)
    target_link_libraries(nfs_game_input_tests PRIVATE nfs_gui comctl32)
    add_test(NAME game.keyboard COMMAND nfs_game_input_tests)
    add_test(NAME gui.dx11 COMMAND nfs_gui_host --verify "${CMAKE_CURRENT_BINARY_DIR}/evidence/$<CONFIG>")
    add_test(NAME gui.dx11-fallback COMMAND nfs_gui_host --verify "${CMAKE_CURRENT_BINARY_DIR}/evidence/$<CONFIG>-fallback" --no-blur)
    set_tests_properties(gui.dx11 gui.dx11-fallback PROPERTIES TIMEOUT 120)
endif()
