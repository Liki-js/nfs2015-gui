set(nfs_toolchain_file "${CMAKE_CURRENT_LIST_DIR}/WindowsToolchain.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${nfs_toolchain_file}")
file(READ "${nfs_toolchain_file}" nfs_windows_toolchain)
string(JSON nfs_sdk_directory GET "${nfs_windows_toolchain}" sdk directory)
cmake_host_system_information(RESULT nfs_kits_root QUERY WINDOWS_REGISTRY
    "HKLM/SOFTWARE/Microsoft/Windows Kits/Installed Roots" VALUE KitsRoot10 VIEW 64)
find_program(nfs_fxc NAMES fxc.exe NO_CACHE NO_DEFAULT_PATH
    HINTS "$ENV{WindowsSdkDir}" "${nfs_kits_root}" PATH_SUFFIXES "bin/${nfs_sdk_directory}/x64")
if(NOT nfs_fxc)
    message(FATAL_ERROR "The pinned Windows SDK ${nfs_sdk_directory} must include the x64 shader compiler (fxc.exe).")
endif()

function(nfs_shader target file entry profile)
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/generated/dxbc/$<CONFIG>")
    set(input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${file}.hlsl")
    set(output "${directory}/${entry}.h")
    add_custom_command(OUTPUT "${output}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${directory}"
        COMMAND "${nfs_fxc}" /nologo /Ges /O3 /T "${profile}" /E "${entry}"
            /Fh "${output}" /Vn "dxbc_${entry}" "${input}"
        DEPENDS "${input}" "${nfs_fxc}"
        VERBATIM)
    target_sources(${target} PRIVATE "${output}")
endfunction()
