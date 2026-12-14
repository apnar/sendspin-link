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
sl_test(led_frames_test led_frames_test.cpp ${CMAKE_SOURCE_DIR}/src/led_frames.cpp)
sl_test(wpa_psk_test wpa_psk_test.cpp ${CMAKE_SOURCE_DIR}/src/wpa_psk.cpp)
sl_test(text_test text_test.cpp)
# The output and the capture against a fake PCM device (their glitch handling and timing)
sl_test(alsa_io_test alsa_io_test.cpp ${CMAKE_SOURCE_DIR}/src/alsa_output.cpp ${CMAKE_SOURCE_DIR}/src/alsa_capture.cpp ${CMAKE_SOURCE_DIR}/src/pcm_kernel.cpp)
# The settings backup and restore's parsing, and the updater's version comparison
sl_test(backup_test backup_test.cpp ${CMAKE_SOURCE_DIR}/src/backup.cpp ${CMAKE_SOURCE_DIR}/src/updater.cpp ${CMAKE_SOURCE_DIR}/src/settings.cpp ${CMAKE_SOURCE_DIR}/src/settings_schema.cpp ${CMAKE_SOURCE_DIR}/src/wpa_psk.cpp)
