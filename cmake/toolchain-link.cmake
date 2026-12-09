# Linux on the Echo Link: armv7 hard-float, musl, static (zig 0.13: clang 18 + libc++ + musl).  Use with
#   cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link -DCMAKE_BUILD_TYPE=Release
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_C_COMPILER ${CMAKE_CURRENT_LIST_DIR}/zig-cc.sh)
set(CMAKE_CXX_COMPILER ${CMAKE_CURRENT_LIST_DIR}/zig-cxx.sh)
set(CMAKE_AR ${CMAKE_CURRENT_LIST_DIR}/zig-ar.sh)
set(CMAKE_RANLIB ${CMAKE_CURRENT_LIST_DIR}/zig-ranlib.sh)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
