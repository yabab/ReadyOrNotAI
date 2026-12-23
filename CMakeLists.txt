cmake_minimum_required(VERSION 3.25)
project(NeoAI LANGUAGES C CXX ASM_MASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static runtime: the DLLs must not depend on redistributables inside the game folder.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

enable_testing()

add_subdirectory(third_party/MinHook EXCLUDE_FROM_ALL)
add_subdirectory(loader)

option(NEOAI_BUILD_MOD "Build the in-game DLL" ON)
option(NEOAI_BUILD_TESTS "Build the unit tests" ON)

add_subdirectory(core)
if(NEOAI_BUILD_TESTS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt)
    add_subdirectory(tests)
endif()
if(NEOAI_BUILD_MOD)
    add_subdirectory(mod)
endif()
