if(NOT WIN32 OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC"
    OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "Use a Windows x64 MSVC toolchain.")
endif()

if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "19.52.37029")
    message(FATAL_ERROR "Use MSVC Build Tools 14.52.37029 or newer for stable C++23.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The project has no C++ modules. Keep the existing compile graph and charset
# definitions when raising the minimum CMake version.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
cmake_policy(SET CMP0204 OLD)
