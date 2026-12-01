# Toolchain for llvm-mingw (clang + lld + libc++, https://github.com/mstorsjo/llvm-mingw).
# On Windows, add llvm-mingw\bin to PATH and pass -DCMAKE_TOOLCHAIN_FILE=llvm-mingw.cmake
# (or simply -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ from an
# llvm-mingw shell). On Linux, set LLVM_MINGW to the extracted folder to cross-compile.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
if(DEFINED ENV{LLVM_MINGW})
    set(prefix "$ENV{LLVM_MINGW}/bin/")
else()
    set(prefix "")
endif()
set(CMAKE_C_COMPILER "${prefix}x86_64-w64-mingw32-clang")
set(CMAKE_CXX_COMPILER "${prefix}x86_64-w64-mingw32-clang++")
set(CMAKE_RC_COMPILER "${prefix}x86_64-w64-mingw32-windres")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
