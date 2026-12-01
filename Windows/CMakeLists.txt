cmake_minimum_required(VERSION 3.20)
project(NarutoNativeLauncherWindows C CXX)

# Native launcher for Windows (Win32), with a console twin for scripts and tests.
# Also builds on Linux/macOS (console only) so the core can be tested anywhere.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_library(nnl_core STATIC
    src/sha256.cpp
    src/json.cpp
    src/core.cpp
    src/cli.cpp
    $<IF:$<BOOL:${WIN32}>,src/platform_win32.cpp,src/platform_posix.cpp>)
target_include_directories(nnl_core PUBLIC src)

if(WIN32)
    target_compile_definitions(nnl_core PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
                                               _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    target_link_libraries(nnl_core PUBLIC bcrypt shell32 ole32 uuid advapi32)
endif()
if(MSVC)
    target_compile_options(nnl_core PUBLIC /utf-8 /W4 /permissive-)
else()
    target_compile_options(nnl_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
    if(MINGW)
        target_link_options(nnl_core PUBLIC -static)
    endif()
endif()

add_executable(NarutoLauncherCli src/main_cli.cpp)
target_link_libraries(NarutoLauncherCli PRIVATE nnl_core)

if(WIN32)
    add_executable(NarutoLauncher WIN32 src/main_gui_win32.cpp res/launcher.rc)
    target_link_libraries(NarutoLauncher PRIVATE nnl_core comctl32 comdlg32 user32 gdi32)
    if(MSVC)
        # The manifest comes from res/launcher.rc (DPI awareness, UTF-8, visual styles).
        target_link_options(NarutoLauncher PRIVATE /MANIFEST:NO)
    else()
        target_link_options(NarutoLauncher PRIVATE -municode)
    endif()
endif()

# Tests: synthetic ISOs and a fake engine. No game data is ever needed.
add_executable(fake_engine tests/fake_engine.c)
enable_testing()
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    if(WIN32)
        set(NNL_PLATFORM windows-x64)
    elseif(APPLE)
        set(NNL_PLATFORM macos-arm64)
    else()
        set(NNL_PLATFORM linux-x64)
    endif()
    set(NNL_IMPORT_TEST "${CMAKE_CURRENT_SOURCE_DIR}/../tests/test_import.py")
    if(EXISTS "${NNL_IMPORT_TEST}")
        add_test(NAME import COMMAND "${Python3_EXECUTABLE}" "${NNL_IMPORT_TEST}" $<TARGET_FILE:NarutoLauncherCli>)
    endif()
    add_test(NAME flow COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_flow.py"
             $<TARGET_FILE:NarutoLauncherCli> --fake-engine $<TARGET_FILE:fake_engine> --platform ${NNL_PLATFORM})
endif()
