cmake_minimum_required(VERSION 3.16)
project(sendspin-link CXX C)

# sendspin-cpp with only the roles the Echo Link uses: player (line/S/PDIF out), source (line in), controller
# (the action button).  Opus stays on (the player takes Opus streams; the source can encode it).
set(SENDSPIN_ENABLE_METADATA OFF CACHE BOOL "" FORCE)
set(SENDSPIN_ENABLE_ARTWORK OFF CACHE BOOL "" FORCE)
set(SENDSPIN_ENABLE_COLOR ON CACHE BOOL "" FORCE)        # the music's colour on the button (button_color)
set(SENDSPIN_ENABLE_VISUALIZER ON CACHE BOOL "" FORCE)   # the ring's visualizer (visualizer setting)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SENDSPIN_USE_CCACHE OFF CACHE BOOL "" FORCE)
# sendspin-cpp's dependencies by commit, not by tag (a tag can move): declared before its own declarations, which
# CMake then ignores (the first declaration of a name wins).  The commits the tags pointed to when pinned
include(FetchContent)
FetchContent_Declare(ArduinoJson GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git
                     GIT_TAG 32520135092970120a5ac165cf45f48e658c421d)          # v7.4.1
FetchContent_Declare(micro_flac GIT_REPOSITORY https://github.com/esphome-libs/micro-flac.git
                     GIT_TAG d0cadb9ded5779d2de8f957530c77845c42770bd           # v0.3.1
                     GIT_SUBMODULES "lib/micro-ogg-demuxer")                    # (the library's own list)
FetchContent_Declare(micro_opus GIT_REPOSITORY https://github.com/esphome-libs/micro-opus.git
                     GIT_TAG 3e9ce44c56ab8007261d68c511f0162599542aa2           # v0.3.5
                     GIT_SUBMODULES "lib/opus" "lib/micro-ogg-demuxer")
FetchContent_Declare(IXWebSocket GIT_REPOSITORY https://github.com/machinezone/IXWebSocket.git
                     GIT_TAG 3d9c87b546f2eb9ac42f4f5d213ea0f191181fe7)          # v13.0.0
FetchContent_Declare(noise_c GIT_REPOSITORY https://github.com/esphome-libs/noise-c.git
                     GIT_TAG a1e08809a1b8f65cd91765ba7d68a6d00648ad61)          # v0.1.13
add_subdirectory(sendspin-cpp)

execute_process(COMMAND git describe --tags --always --dirty WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE SL_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

# link: Linux (Alpine, mainline kernel) on the Link, one static musl binary (zig c++, toolchain-link.cmake);
# host: a PC, stand-ins for protocol tests against a real server
set(SL_TARGET "host" CACHE STRING "link or host")
message(STATUS "sendspin-link target: ${SL_TARGET}")
if(SL_TARGET STREQUAL "link")
    # the player runs as root and parses network input: stack canaries in it and in every library built with it
    # (musl has __stack_chk_fail).  Not PIE: zig 0.13 makes no static PIE for this target
    add_compile_options(-fstack-protector-strong)
endif()

# shared helpers (src/util): the clock, the log, files, commands, text and JSON, network facts
set(SL_UTIL_SOURCES ${CMAKE_SOURCE_DIR}/src/util/fs.cpp ${CMAKE_SOURCE_DIR}/src/util/log.cpp
    ${CMAKE_SOURCE_DIR}/src/util/netinfo.cpp ${CMAKE_SOURCE_DIR}/src/util/proc.cpp ${CMAKE_SOURCE_DIR}/src/util/text.cpp)
set(SL_SOURCES ${SL_UTIL_SOURCES} src/main.cpp src/app.cpp src/app_ha.cpp src/app_web.cpp src/app_setup.cpp src/options.cpp src/board.cpp src/clock_sync.cpp
    src/net_control.cpp src/system_info.cpp src/mdns_responder.cpp src/settings.cpp src/settings_schema.cpp src/wpa_psk.cpp src/backup.cpp src/updater.cpp src/ssh_keys.cpp src/ha_bridge.cpp src/web_ui.cpp src/esphome_api.cpp src/gatt_server.cpp src/improv.cpp src/ble_peripheral.cpp src/bt_radio.cpp src/bt_audio.cpp src/bt_sdp.cpp src/avdtp.cpp src/avrcp.cpp src/sbc_decoder.cpp src/app_bluetooth.cpp src/third_party/file_persistence_provider.cpp)
set(SL_HW_SOURCES src/alsa_capture.cpp src/alsa_output.cpp src/pcm_kernel.cpp src/alsa_ctl.cpp src/link_hw.cpp src/sub_hw.cpp src/link_leds.cpp src/led_frames.cpp src/link_controls.cpp src/latency_probe.cpp)
if(SL_TARGET STREQUAL "link")
    list(APPEND SL_SOURCES ${SL_HW_SOURCES})
endif()
add_executable(sendspin-link ${SL_SOURCES})
target_include_directories(sendspin-link PRIVATE src src/third_party)
target_compile_features(sendspin-link PRIVATE cxx_std_20)
target_compile_definitions(sendspin-link PRIVATE SENDSPIN_LINK_VERSION="${SL_VERSION}")
target_link_libraries(sendspin-link PRIVATE sendspin)
if(SL_TARGET STREQUAL "link")
    target_compile_definitions(sendspin-link PRIVATE SL_DEVICE=1)
    # fully static (musl, libc++): runs on any rootfs, Alpine's included
    target_link_options(sendspin-link PRIVATE -static)
    # and stripped beside it (sendspin-link.stripped: what linux/build-rootfs.sh installs), when zig is the toolchain
    if(CMAKE_CXX_COMPILER MATCHES "zig-cxx")
        add_custom_command(TARGET sendspin-link POST_BUILD
            COMMAND ${CMAKE_SOURCE_DIR}/cmake/zig-objcopy.sh --strip-all $<TARGET_FILE:sendspin-link>
                    $<TARGET_FILE:sendspin-link>.stripped
            COMMENT "stripping sendspin-link")
    endif()
endif()

# libFuzzer harnesses for the parsers that take network input (fuzz/, clang only)
option(SL_FUZZ "build the fuzz harnesses" OFF)
if(SL_FUZZ)
    add_subdirectory(fuzz)
endif()

# unit tests (tests/CMakeLists.txt); the fuzz build has them too
option(SL_TESTS "build the unit tests" OFF)
if(SL_TESTS OR SL_FUZZ)
    enable_testing()
    add_subdirectory(tests)
endif()
