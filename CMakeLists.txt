cmake_minimum_required(VERSION 3.16)
project(sendspin-link CXX C)

# sendspin-cpp with only the roles the Echo Link uses: player (line/S/PDIF out), source (line in), controller
# (the knob and button, later).  Opus stays on (the player takes Opus streams; the source can encode it).
set(SENDSPIN_ENABLE_METADATA OFF CACHE BOOL "" FORCE)
set(SENDSPIN_ENABLE_ARTWORK OFF CACHE BOOL "" FORCE)
set(SENDSPIN_ENABLE_COLOR OFF CACHE BOOL "" FORCE)
set(SENDSPIN_ENABLE_VISUALIZER OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SENDSPIN_USE_CCACHE OFF CACHE BOOL "" FORCE)
add_subdirectory(sendspin-cpp)

execute_process(COMMAND git describe --always --dirty WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE SL_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

# android: the tethered Fire OS boot (NDK); link: Linux (Alpine) on the Link, one static musl binary (zig c++,
# toolchain-link.cmake); host: a PC, stand-ins for protocol tests against a real server
set(SL_TARGET "" CACHE STRING "android, link or host")
if(NOT SL_TARGET)
    if(ANDROID)
        set(SL_TARGET android)
    else()
        set(SL_TARGET host)
    endif()
endif()
message(STATUS "sendspin-link target: ${SL_TARGET}")

set(SL_SOURCES src/main.cpp src/settings.cpp src/web_ui.cpp src/esphome_api.cpp sendspin-cpp/examples/common/file_persistence_provider.cpp)
set(SL_HW_SOURCES src/alsa_capture.cpp src/alsa_output.cpp src/alsa_ctl.cpp src/link_hw.cpp src/latency_probe.cpp)
if(SL_TARGET STREQUAL "android")
    list(APPEND SL_SOURCES ${SL_HW_SOURCES} src/opensl_output.cpp src/mdns_android.cpp)
elseif(SL_TARGET STREQUAL "link")
    list(APPEND SL_SOURCES ${SL_HW_SOURCES} src/mdns_responder.cpp)
endif()
add_executable(sendspin-link ${SL_SOURCES})
target_include_directories(sendspin-link PRIVATE src sendspin-cpp/examples/common)
target_compile_features(sendspin-link PRIVATE cxx_std_20)
target_compile_definitions(sendspin-link PRIVATE SENDSPIN_LINK_VERSION="${SL_VERSION}")
if(SL_TARGET STREQUAL "android" OR SL_TARGET STREQUAL "link")
    target_compile_definitions(sendspin-link PRIVATE SL_LINK_HW=1)
endif()
if(SL_TARGET STREQUAL "android")
    target_link_libraries(sendspin-link PRIVATE sendspin OpenSLES log dl)
    # one file to push: libc++ static (ANDROID_STL=c++_static), nothing beyond the system's own libraries
    target_link_options(sendspin-link PRIVATE -static-libstdc++)
    # noise-c's noise_pattern_expand() memchr()s NOISE_MAX_TOKENS bytes of a pattern table shorter than that (it stops
    # at the end token, so nothing past it is read); bionic's FORTIFY aborts on the length alone ("memchr: prevented
    # read past end of buffer", the Echo Link 2026-12-09, at the first connection).  Only that library goes without it
    if(TARGET noise_c)
        target_compile_options(noise_c PRIVATE -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0)
    endif()
elseif(SL_TARGET STREQUAL "link")
    # fully static (musl, libc++): runs on any rootfs, Alpine's included
    target_link_libraries(sendspin-link PRIVATE sendspin)
    target_link_options(sendspin-link PRIVATE -static)
else()
    target_link_libraries(sendspin-link PRIVATE sendspin)
endif()
