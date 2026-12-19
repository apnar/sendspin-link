# Unit tests (not fuzzers: run them, each says what failed).  Any compiler with AddressSanitizer:
#   cmake -S . -B build-test -DSL_TESTS=ON && cmake --build build-test && ctest --test-dir build-test
# SL_TEST_SANITIZE=thread: the same tests under ThreadSanitizer (CI's tsan job) instead of ASan + UBSan
set(SL_TEST_SANITIZE "address" CACHE STRING "address or thread")
if(SL_TEST_SANITIZE STREQUAL "thread")
    set(SL_TEST_FLAGS -fsanitize=thread -fno-omit-frame-pointer -g -O1)
else()
    set(SL_TEST_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -O1)
endif()
function(sl_test name)
    add_executable(${name} ${ARGN} ${SL_UTIL_SOURCES})
    target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_compile_features(${name} PRIVATE cxx_std_20)
    target_compile_options(${name} PRIVATE ${SL_TEST_FLAGS})
    target_link_options(${name} PRIVATE ${SL_TEST_FLAGS})
    add_test(NAME ${name} COMMAND ${name})
endfunction()
# Improv's rules with a stand-in radio
sl_test(improv_test improv_test.cpp ${CMAKE_SOURCE_DIR}/src/gatt_server.cpp ${CMAKE_SOURCE_DIR}/src/improv.cpp)
sl_test(crossover_test crossover_test.cpp)
sl_test(dac_volume_test dac_volume_test.cpp)
sl_test(settings_page_test settings_page_test.cpp ${CMAKE_SOURCE_DIR}/src/settings.cpp ${CMAKE_SOURCE_DIR}/src/settings_schema.cpp ${CMAKE_SOURCE_DIR}/src/wpa_psk.cpp)
# The boards: the device tree's compatible to a board, and the settings each board has the hardware for
sl_test(board_test board_test.cpp ${CMAKE_SOURCE_DIR}/src/board.cpp ${CMAKE_SOURCE_DIR}/src/settings.cpp ${CMAKE_SOURCE_DIR}/src/settings_schema.cpp ${CMAKE_SOURCE_DIR}/src/wpa_psk.cpp)
sl_test(led_frames_test led_frames_test.cpp ${CMAKE_SOURCE_DIR}/src/led_frames.cpp)
sl_test(wpa_psk_test wpa_psk_test.cpp ${CMAKE_SOURCE_DIR}/src/wpa_psk.cpp)
sl_test(text_test text_test.cpp)
# The settings page's SSH keys: what goes into authorized_keys
sl_test(ssh_keys_test ssh_keys_test.cpp ${CMAKE_SOURCE_DIR}/src/ssh_keys.cpp)
# The log's deferred lines (the audio threads')
sl_test(log_test log_test.cpp)
# The time zone file for Home Assistant's zone, read back by the C library
sl_test(clock_test clock_test.cpp ${CMAKE_SOURCE_DIR}/src/clock_sync.cpp)
# The mDNS responder's answers to crafted queries (no socket)
sl_test(mdns_test mdns_test.cpp ${CMAKE_SOURCE_DIR}/src/mdns_responder.cpp)
# the responder as a filter for tests/mdns_interop_test.py (python-zeroconf builds the queries and reads the replies)
add_executable(mdns_tool mdns_tool.cpp ${CMAKE_SOURCE_DIR}/src/mdns_responder.cpp ${SL_UTIL_SOURCES})
target_include_directories(mdns_tool PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(mdns_tool PRIVATE cxx_std_20)
# The output and the capture against a fake PCM device (their glitch handling and timing)
sl_test(alsa_io_test alsa_io_test.cpp ${CMAKE_SOURCE_DIR}/src/alsa_output.cpp ${CMAKE_SOURCE_DIR}/src/alsa_capture.cpp ${CMAKE_SOURCE_DIR}/src/pcm_kernel.cpp)
# The settings backup and restore's parsing, and the updater's version comparison
sl_test(backup_test backup_test.cpp ${CMAKE_SOURCE_DIR}/src/backup.cpp ${CMAKE_SOURCE_DIR}/src/updater.cpp ${CMAKE_SOURCE_DIR}/src/settings.cpp ${CMAKE_SOURCE_DIR}/src/settings_schema.cpp ${CMAKE_SOURCE_DIR}/src/wpa_psk.cpp)
# SBC against BlueZ's decoder (tests/data/sbc), and Bluetooth audio's protocols and drift resampler
sl_test(sbc_test sbc_test.cpp ${CMAKE_SOURCE_DIR}/src/sbc_decoder.cpp)
target_compile_definitions(sbc_test PRIVATE SL_TEST_DATA="${CMAKE_SOURCE_DIR}/tests/data")
sl_test(bt_proto_test bt_proto_test.cpp ${CMAKE_SOURCE_DIR}/src/bt_sdp.cpp ${CMAKE_SOURCE_DIR}/src/avdtp.cpp ${CMAKE_SOURCE_DIR}/src/avrcp.cpp)
