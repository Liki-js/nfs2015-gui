cmake_minimum_required(VERSION 3.24)
project(NFS2015GuiAsiFixture LANGUAGES CXX)

set(BUILD_TESTING OFF)
get_filename_component(project_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_subdirectory("${project_root}" project EXCLUDE_FROM_ALL)

set(fixture_runtime "${CMAKE_CURRENT_BINARY_DIR}/runtime/$<CONFIG>")
set(host "${project_root}/tools/gui_host")

add_executable(gui_asi_fixture launcher.cpp)
target_compile_features(gui_asi_fixture PRIVATE cxx_std_20)
target_compile_options(gui_asi_fixture PRIVATE /W4 /permissive- /utf-8)
target_compile_definitions(gui_asi_fixture PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_link_libraries(gui_asi_fixture PRIVATE shell32)
set_target_properties(gui_asi_fixture PROPERTIES
    OUTPUT_NAME NFS2015AsiFixture RUNTIME_OUTPUT_DIRECTORY "${fixture_runtime}")

add_library(gui_asi_module MODULE module.cpp
    "${host}/benchmarks.cpp"
    "${host}/main.cpp"
    "${host}/renderer.cpp"
    "${host}/verification.cpp")
target_compile_options(gui_asi_module PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
target_include_directories(gui_asi_module PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/project/generated")
target_link_libraries(gui_asi_module PRIVATE nfs_gui windowscodecs ole32 shell32 psapi)
set_target_properties(gui_asi_module PROPERTIES
    OUTPUT_NAME NFS2015GuiFixture SUFFIX ".asi"
    LIBRARY_OUTPUT_DIRECTORY "${fixture_runtime}/plugins")

add_custom_target(gui_asi_assets
    COMMAND ${CMAKE_COMMAND} -E make_directory "${fixture_runtime}/assets/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_LIST_DIR}/fixture.ini" "${fixture_runtime}/global.ini"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${project_root}/assets/fonts/Barlow-Medium.ttf"
        "${project_root}/assets/fonts/Barlow-SemiBold.ttf"
        "${fixture_runtime}/assets/fonts"
    VERBATIM)
add_dependencies(gui_asi_fixture gui_asi_module gui_asi_assets)
