cmake_minimum_required(VERSION 4.5.1)
project(NFS2015Gui VERSION 0.1.1 LANGUAGES C CXX)

include(cmake/WindowsBuild.cmake NO_POLICY_SCOPE)

include(CTest)
option(NFS_GUI_ANALYZE "Run the MSVC analyzer on project sources" OFF)
option(NFS_GUI_BUILD_EXTERNAL_OVERLAY "Build the archived External Overlay" OFF)

set(imgui_dir external/imgui)
set(imgui_headers "${CMAKE_CURRENT_BINARY_DIR}/generated/imgui")
# Export just the headers of each target. The vendor source tree contains both backends.
foreach(header IN ITEMS imgui.h imgui_internal.h imconfig.h imstb_rectpack.h imstb_textedit.h imstb_truetype.h)
    configure_file("${imgui_dir}/${header}" "${imgui_headers}/core/${header}" COPYONLY)
endforeach()
add_library(nfs_imgui STATIC
    ${imgui_dir}/imgui.cpp
    ${imgui_dir}/imgui_draw.cpp
    ${imgui_dir}/imgui_tables.cpp
    ${imgui_dir}/imgui_widgets.cpp)
target_include_directories(nfs_imgui SYSTEM PUBLIC "${imgui_headers}/core")
foreach(backend IN ITEMS win32 dx11)
    set(name "imgui_impl_${backend}")
    configure_file("${imgui_dir}/backends/${name}.h" "${imgui_headers}/${backend}/${name}.h" COPYONLY)
    add_library(nfs_imgui_${backend} STATIC "${imgui_dir}/backends/${name}.cpp")
    target_include_directories(nfs_imgui_${backend} SYSTEM PUBLIC "${imgui_headers}/${backend}")
    target_link_libraries(nfs_imgui_${backend} PUBLIC nfs_imgui)
endforeach()
foreach(target IN ITEMS nfs_imgui nfs_imgui_win32 nfs_imgui_dx11)
    target_compile_features(${target} PUBLIC cxx_std_23)
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
endforeach()
target_link_libraries(nfs_imgui_win32 PRIVATE dwmapi)
target_link_libraries(nfs_imgui_dx11 PRIVATE d3dcompiler)

function(nfs_target target)
    target_compile_features(${target} PUBLIC cxx_std_23)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
    if(NFS_GUI_ANALYZE)
        target_compile_options(${target} PRIVATE /analyze)
    endif()
endfunction()

function(nfs_windows_target target)
    nfs_target(${target})
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
endfunction()

include(cmake/Shaders.cmake)

add_library(nfs_core STATIC src/core/color.cpp src/core/animation.cpp)
nfs_target(nfs_core)
target_include_directories(nfs_core PUBLIC src/core)

add_library(nfs_frame_rate STATIC src/features/frame_rate/frame_rate.cpp)
nfs_target(nfs_frame_rate)
target_include_directories(nfs_frame_rate PUBLIC src/features/frame_rate)

add_library(nfs_settings STATIC src/settings/settings.cpp)
nfs_target(nfs_settings)
target_include_directories(nfs_settings PUBLIC src/settings)
target_link_libraries(nfs_settings PUBLIC nfs_core)

add_library(nfs_settings_win32 STATIC src/platform/settings_win32/settings_storage.cpp)
nfs_windows_target(nfs_settings_win32)
target_include_directories(nfs_settings_win32 PUBLIC src/platform/settings_win32)
target_link_libraries(nfs_settings_win32 PUBLIC nfs_settings PRIVATE shell32 ole32)

add_library(nfs_log_win32 STATIC src/platform/log_win32/log.cpp)
nfs_windows_target(nfs_log_win32)
target_include_directories(nfs_log_win32 PUBLIC src/platform/log_win32)

add_library(nfs_ui STATIC src/gui/gui.cpp src/gui/general_page.cpp src/gui/frame_rate_page.cpp src/gui/theme.cpp src/gui/widgets.cpp)
nfs_target(nfs_ui)
target_include_directories(nfs_ui PUBLIC src/gui)
target_link_libraries(nfs_ui PUBLIC nfs_core nfs_settings nfs_imgui nfs_frame_rate PRIVATE nfs_log_win32)

add_library(nfs_platform_win32 STATIC src/platform/win32/input.cpp)
nfs_windows_target(nfs_platform_win32)
target_include_directories(nfs_platform_win32 PUBLIC src/platform/win32)
target_link_libraries(nfs_platform_win32 PRIVATE nfs_ui nfs_imgui_win32)

add_library(nfs_renderer_dx11 STATIC src/renderer/dx11/blur.cpp src/renderer/dx11/pass.cpp)
nfs_windows_target(nfs_renderer_dx11)
target_include_directories(nfs_renderer_dx11 PUBLIC src/renderer/dx11
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/dxbc/$<CONFIG>")
target_link_libraries(nfs_renderer_dx11 PRIVATE nfs_log_win32)
nfs_shader(nfs_renderer_dx11 fullscreen vertex vs_5_0)
nfs_shader(nfs_renderer_dx11 blur downsample ps_5_0)
nfs_shader(nfs_renderer_dx11 blur downsample_region ps_5_0)
nfs_shader(nfs_renderer_dx11 blur horizontal ps_5_0)
nfs_shader(nfs_renderer_dx11 blur vertical ps_5_0)

add_library(nfs_frame_gui_dx11 STATIC src/runtime/dx11/frame_gui.cpp)
nfs_windows_target(nfs_frame_gui_dx11)
target_include_directories(nfs_frame_gui_dx11 PUBLIC src/runtime/dx11)
target_link_libraries(nfs_frame_gui_dx11 PUBLIC nfs_renderer_dx11 PRIVATE nfs_ui nfs_log_win32 nfs_imgui_dx11)

# The standalone executable and the ASI fixture package the same Test Host objects.
add_library(nfs_gui_host_code OBJECT
    tools/gui_host/benchmarks.cpp
    tools/gui_host/blur_verification.cpp
    tools/gui_host/main.cpp
    tools/gui_host/renderer.cpp
    tools/gui_host/verification.cpp)
nfs_windows_target(nfs_gui_host_code)
target_compile_definitions(nfs_gui_host_code PRIVATE NFS_GUI_VERSION="${PROJECT_VERSION}")
target_include_directories(nfs_gui_host_code PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/dxbc/$<CONFIG>")
nfs_shader(nfs_gui_host_code scene night_scene ps_5_0)
nfs_shader(nfs_gui_host_code state_probe state_probe cs_5_0)
target_link_libraries(nfs_gui_host_code PRIVATE nfs_ui nfs_frame_rate nfs_settings_win32 nfs_log_win32
    nfs_platform_win32 nfs_frame_gui_dx11 nfs_imgui_win32 nfs_imgui_dx11
    d3d11 dwmapi windowscodecs ole32 shell32 psapi)

add_executable(nfs_gui_host WIN32)
target_link_libraries(nfs_gui_host PRIVATE nfs_gui_host_code)
set_target_properties(nfs_gui_host PROPERTIES OUTPUT_NAME NFS2015GuiHost)

set(minhook_dir external/minhook)
add_library(nfs_min_hook STATIC
    ${minhook_dir}/src/buffer.c
    ${minhook_dir}/src/hook.c
    ${minhook_dir}/src/trampoline.c
    ${minhook_dir}/src/hde/hde64.c)
target_include_directories(nfs_min_hook SYSTEM PUBLIC ${minhook_dir}/include)

add_library(nfs_input_routing STATIC src/input/input_router.cpp src/input/input_queue.cpp)
nfs_target(nfs_input_routing)
target_include_directories(nfs_input_routing PUBLIC src/input)

set(game_input_sources src/game/window_input.cpp src/game/imgui_input_adapter.cpp)
add_library(nfs_game_asi MODULE
    src/game/entry.cpp
    src/game/frame_session.cpp
    src/game/runtime.cpp
    ${game_input_sources})
nfs_windows_target(nfs_game_asi)
target_compile_definitions(nfs_game_asi PRIVATE NFS_GUI_VERSION="${PROJECT_VERSION}")
target_link_libraries(nfs_game_asi PRIVATE nfs_ui nfs_frame_rate nfs_settings_win32 nfs_log_win32
    nfs_frame_gui_dx11 nfs_imgui_win32 nfs_imgui_dx11 nfs_min_hook nfs_input_routing d3d11 comctl32)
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
set_target_properties(nfs_gui_host PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/runtime/$<CONFIG>")

install(TARGETS nfs_gui_host RUNTIME DESTINATION .)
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
    nfs_target(nfs_gui_core_tests)
    target_link_libraries(nfs_gui_core_tests PRIVATE nfs_core nfs_settings)
    add_test(NAME gui.core COMMAND nfs_gui_core_tests)

    add_executable(nfs_frame_rate_tests tests/frame_rate_tests.cpp)
    nfs_target(nfs_frame_rate_tests)
    target_link_libraries(nfs_frame_rate_tests PRIVATE nfs_frame_rate)
    add_test(NAME feature.frame_rate COMMAND nfs_frame_rate_tests)

    add_executable(nfs_settings_storage_tests tests/settings_storage_tests.cpp)
    nfs_windows_target(nfs_settings_storage_tests)
    target_link_libraries(nfs_settings_storage_tests PRIVATE nfs_settings_win32)
    add_test(NAME settings.storage COMMAND nfs_settings_storage_tests)

    add_executable(nfs_game_input_tests tests/game_input_tests.cpp ${game_input_sources})
    nfs_windows_target(nfs_game_input_tests)
    target_include_directories(nfs_game_input_tests PRIVATE src/game)
    target_link_libraries(nfs_game_input_tests PRIVATE nfs_ui nfs_imgui_win32 nfs_input_routing nfs_log_win32 comctl32)
    add_test(NAME game.keyboard COMMAND nfs_game_input_tests)
    add_executable(nfs_input_routing_tests tests/input_routing_tests.cpp)
    nfs_target(nfs_input_routing_tests)
    target_link_libraries(nfs_input_routing_tests PRIVATE nfs_input_routing)
    add_test(NAME game.input_routing COMMAND nfs_input_routing_tests)
    add_executable(nfs_game_lifecycle_tests tests/runtime_lifecycle_tests.cpp)
    nfs_target(nfs_game_lifecycle_tests)
    target_include_directories(nfs_game_lifecycle_tests PRIVATE src/game)
    add_test(NAME game.lifecycle COMMAND nfs_game_lifecycle_tests)
    add_executable(nfs_game_graphics_tests tests/game_graphics_tests.cpp src/game/frame_session.cpp
        src/game/runtime.cpp ${game_input_sources})
    nfs_windows_target(nfs_game_graphics_tests)
    target_include_directories(nfs_game_graphics_tests PRIVATE src/game)
    target_link_libraries(nfs_game_graphics_tests PRIVATE nfs_ui nfs_frame_rate nfs_settings_win32 nfs_log_win32
        nfs_frame_gui_dx11 nfs_imgui_win32 nfs_imgui_dx11 nfs_input_routing d3d11 comctl32)
    add_test(NAME game.graphics COMMAND nfs_game_graphics_tests "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
        "${CMAKE_CURRENT_BINARY_DIR}/evidence/$<CONFIG>-game-graphics")
    add_test(NAME gui.dx11 COMMAND nfs_gui_host --verify "${CMAKE_CURRENT_BINARY_DIR}/evidence/$<CONFIG>")
    add_test(NAME gui.dx11-fallback COMMAND nfs_gui_host --verify "${CMAKE_CURRENT_BINARY_DIR}/evidence/$<CONFIG>-fallback" --no-blur)
    set_tests_properties(game.graphics gui.dx11 gui.dx11-fallback PROPERTIES TIMEOUT 120)
endif()

include(cmake/Architecture.cmake)
nfs_expect_links(nfs_core)
nfs_expect_links(nfs_frame_rate)
nfs_expect_links(nfs_settings PUBLIC nfs_core)
nfs_expect_links(nfs_settings_win32 PUBLIC nfs_settings PRIVATE shell32 ole32)
nfs_expect_links(nfs_log_win32)
nfs_expect_links(nfs_imgui)
nfs_expect_links(nfs_imgui_win32 PUBLIC nfs_imgui PRIVATE dwmapi)
nfs_expect_links(nfs_imgui_dx11 PUBLIC nfs_imgui PRIVATE d3dcompiler)
nfs_expect_links(nfs_ui PUBLIC nfs_core nfs_settings nfs_imgui nfs_frame_rate PRIVATE nfs_log_win32)
nfs_expect_links(nfs_platform_win32 PRIVATE nfs_ui nfs_imgui_win32)
nfs_expect_links(nfs_renderer_dx11 PRIVATE nfs_log_win32)
nfs_expect_links(nfs_frame_gui_dx11 PUBLIC nfs_renderer_dx11 PRIVATE nfs_ui nfs_log_win32 nfs_imgui_dx11)
nfs_expect_links(nfs_gui_host_code PRIVATE nfs_ui nfs_frame_rate nfs_settings_win32 nfs_log_win32
    nfs_platform_win32 nfs_frame_gui_dx11 nfs_imgui_win32 nfs_imgui_dx11
    d3d11 dwmapi windowscodecs ole32 shell32 psapi)
nfs_expect_links(nfs_gui_host PRIVATE nfs_gui_host_code)
nfs_expect_links(nfs_min_hook)
nfs_expect_links(nfs_input_routing)
nfs_expect_links(nfs_game_asi PRIVATE nfs_ui nfs_frame_rate nfs_settings_win32 nfs_log_win32
    nfs_frame_gui_dx11 nfs_imgui_win32 nfs_imgui_dx11 nfs_min_hook nfs_input_routing d3d11 comctl32)
if(BUILD_TESTING)
    nfs_expect_links(nfs_gui_core_tests PRIVATE nfs_core nfs_settings)
    nfs_expect_links(nfs_frame_rate_tests PRIVATE nfs_frame_rate)
    nfs_expect_links(nfs_settings_storage_tests PRIVATE nfs_settings_win32)
    nfs_expect_links(nfs_game_input_tests PRIVATE nfs_ui nfs_imgui_win32 nfs_input_routing nfs_log_win32 comctl32)
    nfs_expect_links(nfs_input_routing_tests PRIVATE nfs_input_routing)
    nfs_expect_links(nfs_game_lifecycle_tests)
    nfs_expect_links(nfs_game_graphics_tests PRIVATE nfs_ui nfs_frame_rate nfs_settings_win32 nfs_log_win32
        nfs_frame_gui_dx11 nfs_imgui_win32 nfs_imgui_dx11 nfs_input_routing d3d11 comctl32)
endif()
nfs_check_targets("${CMAKE_CURRENT_SOURCE_DIR}/src")

if(NFS_GUI_BUILD_EXTERNAL_OVERLAY)
    add_subdirectory(tools/game_overlay)
endif()
