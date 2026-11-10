cmake_minimum_required(VERSION 3.28)

project(3dProject
    VERSION 0.1.0
    DESCRIPTION "3D Action Tech Demo - DX12 Client + IOCP Dedicated Server"
    LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "This project targets Windows only (WinAPI / DirectX 12 / IOCP).")
endif()

# ---------------------------------------------------------------------------
# Global settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# Put every binary in one place so Client/Server/Tests can find shared runtime files.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/$<CONFIG>)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib/$<CONFIG>)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib/$<CONFIG>)

option(PROJECT_BUILD_TESTS "Build unit tests" ON)

# ---------------------------------------------------------------------------
# Shared compile options (applied per-target via project_options)
# ---------------------------------------------------------------------------
add_library(project_options INTERFACE)
target_compile_definitions(project_options INTERFACE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    _WIN32_WINNT=0x0A00)          # Windows 10+

if(MSVC)
    target_compile_options(project_options INTERFACE
        /W4                        # high warning level
        /permissive-               # strict standard conformance
        /Zc:__cplusplus            # correct __cplusplus macro
        /Zc:preprocessor           # conforming preprocessor
        /utf-8                     # source & execution charset
        /MP                        # parallel compilation
        $<$<CONFIG:Release>:/O2 /Oi /GL>)
    target_link_options(project_options INTERFACE
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>)
endif()

# ---------------------------------------------------------------------------
# Modules
# ---------------------------------------------------------------------------
if(PROJECT_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(Common)
if(PROJECT_BUILD_TESTS)
    add_subdirectory(Common/tests) # defines TestHarness used by Server/tests
endif()
add_subdirectory(Tools/Soulgem)   # asset cooker + reader (Client depends on it)
add_subdirectory(Server)
add_subdirectory(Client)

set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT Server)
